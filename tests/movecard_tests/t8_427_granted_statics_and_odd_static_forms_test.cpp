/** @file t8_427_granted_statics_and_odd_static_forms_test.cpp
 *  @brief An alternative cost an Effect grants to the next spell (`Mode$ AlternativeCost` hosted by a `ForgetOnCast$`
 *         effect), with the cost `PayLife<ConvertedManaCost>`. Reads Marshland Bloodcaster's real Forge script when
 *         FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Marshland Bloodcaster's effect on a made-up instant, so the payment tests need no Forge checkout.
const char *kScripts[][2] = {
    {"prep", "Name:Test Prep\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Effect | StaticAbilities$ Blood | ForgetOnCast$ Card.YouCtrl\n"
             "SVar:Blood:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ "
             "PayLife<ConvertedManaCost> | Description$ x\n"},
    {"big", "Name:Test Big\nManaCost:3 B\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"blaze", "Name:Test Blaze\nManaCost:X R\nTypes:Instant\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$xPaid\n"},
};

QString marshlandScript()
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/m/marshland_bloodcaster.txt");
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Prep", "Test Big", "Test Blaze", "Marshland Bloodcaster"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class GrantedAltCostTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        if (const QString real = marshlandScript(); !real.isEmpty()) {
            server.library.addScript("marshland_bloodcaster", real);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(int life = 40)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = life,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode resolveSpell(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        return resolve(player, card, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    bool paid = false;
    std::string cost;
};

Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, bool alt, int x = -1)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    if (alt) {
        cmd.set_alt_cost(true);
    }
    if (x >= 0) {
        cmd.set_x(x);
    }
    ResponseContainer rc(0);
    Paid result;
    result.code = player->cmdPayCost(cmd, rc, ges);
    if (auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
        result.paid = response->paid();
        result.cost = response->cost();
    }
    return result;
}

// Casts and resolves the prep spell so its ForgetOnCast effect is running.
void runPrep(Server_Player *player, Server_Card *prep)
{
    GameEventStorage ges;
    Command_ResolveCard cmd;
    cmd.set_card_id(prep->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
}

// Only a "next spell you cast" effect is read at payment, and only an ungated cost for spells: the rest stays manual.
TEST_F(GrantedAltCostTest, OtherEffectHostedCostsStayUnsupported)
{
    const QString effect = "Name:Sample\nManaCost:U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Blood%1\n"
                           "SVar:Blood:Mode$ AlternativeCost | ValidSA$ %2 | ValidPlayer$ You | Cost$ %3\n";
    const auto supported = [&effect](const QString &link, const QString &sa, const QString &cost) {
        const rules::CardScript script = rules::CardScript::parse(effect.arg(link, sa, cost));
        return rules::checkSupport(script.faces.first()).abilities.first().supported;
    };
    const QString next = " | ForgetOnCast$ Card.YouCtrl";
    const QString life = "PayLife<ConvertedManaCost>";
    EXPECT_TRUE(supported(next, "Spell", life));
    EXPECT_FALSE(supported("", "Spell", life));
    EXPECT_FALSE(supported(next, "Activated.Unearth", life));
    EXPECT_FALSE(supported(next, "Spell.Self", life));
    EXPECT_FALSE(supported(next, "Spell", "PayLife<Y>"));
}

TEST_F(GrantedAltCostTest, MarshlandBloodcasterScriptIsFullySupported)
{
    const QString real = marshlandScript();
    if (real.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardScript script = rules::CardScript::parse(real);
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities.first().supported) << support.abilities.first().reasons.join(", ").toStdString();
}

TEST_F(GrantedAltCostTest, TheNextSpellMayBePaidWithLifeEqualToItsManaValue)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *first = put(p, "Test Big", ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(p, first, ges, true);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.paid);
    EXPECT_EQ(p->getLifeTotal(), 36);

    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage back;
    ASSERT_EQ(p->cmdUndoMana(undo, rc, back), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(GrantedAltCostTest, OnlyTheBoundSpellGetsTheCost)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    put(p, "Test Big", ZoneNames::STACK); // binds the effect
    Server_Card *second = put(p, "Test Big", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, second, ges, true).paid);
    Server_Card *theirs = put(players[1], "Test Big", ZoneNames::STACK);
    EXPECT_FALSE(pay(players[1], theirs, ges, true).paid);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(GrantedAltCostTest, LifeThePlayerDoesNotHaveCannotBePaid)
{
    startGame(3);
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *spell = put(p, "Test Big", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, true).paid);
    EXPECT_EQ(p->getLifeTotal(), 3);
}

TEST_F(GrantedAltCostTest, XIsZeroWhenPaidWithLife)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *spell = put(p, "Test Blaze", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, true, 5).paid);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_TRUE(pay(p, spell, ges, true).paid);
    EXPECT_EQ(p->getLifeTotal(), 39); // mana value of {X}{R} with X = 0
}

TEST_F(GrantedAltCostTest, TheRealBloodcasterAbilityGrantsTheCost)
{
    if (marshlandScript().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Card *bloodcaster = put(p, "Marshland Bloodcaster");
    Command_ActivateAbility activate;
    activate.set_card_id(bloodcaster->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    ASSERT_FALSE(zone(p, ZoneNames::STACK)->getCards().isEmpty());
    runPrep(p, zone(p, ZoneNames::STACK)->getCards().last());

    Server_Card *spell = put(p, "Test Big", ZoneNames::STACK);
    EXPECT_TRUE(pay(p, spell, ges, true).paid);
    EXPECT_EQ(p->getLifeTotal(), 36);
}

} // namespace
