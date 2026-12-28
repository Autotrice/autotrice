/** @file t8_469_sacrificed_as_a_spell_cost_and_self_test.cpp
 *  @brief TRAIN-T8-469: a spell's own `Cost$ ... Sac<...>` records what it sacrificed, so the later
 *         `ConditionDefined$ Sacrificed` / `Defined$ Sacrificed` links read the card that paid (CR 601.2h).
 *         Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

// CostPayer::pay has a frame of over 1 MB in an unoptimized MSVC build, more than the default 1 MB stack:
// reserve room for it so this test runs in Debug as well as Release.
#if defined(_MSC_VER)
#pragma comment(linker, "/STACK:8388608")
#endif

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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gem", "Name:Test Gem\nManaCost:1\nTypes:Artifact Creature Golem\nPT:1/1\n"},
    // A spell whose own cost sacrifices a creature; the "if it was" branch reads ConditionDefined$ Sacrificed.
    {"sactest", "Name:Test Sac Spell\nManaCost:no cost\nTypes:Instant\n"
                "A:SP$ Draw | Cost$ Sac<1/Creature> | NumCards$ 1 | SubAbility$ DBIfArtifact\n"
                "SVar:DBIfArtifact:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ Artifact | "
                "LifeAmount$ 4\n"},
    // The same "if it was" branch without a sacrifice in the cost: nothing produces the paid card.
    {"nosac", "Name:Test No Sac\nManaCost:no cost\nTypes:Instant\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBIfArtifact\n"
              "SVar:DBIfArtifact:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ Artifact | "
              "LifeAmount$ 4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gem", "Test Sac Spell", "Test No Sac"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Whether the script's whole face is supported: one ability entry, and it is supported.
bool supported(const QString &script)
{
    const rules::CardScript parsed = rules::CardScript::parse(script);
    if (parsed.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(parsed.faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

struct Pay
{
    bool preview = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    bool hasPayment = false;
};

class T8469SacrificedAsASpellCostAndSelfTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    /// Answers the open alternative-cost prompt with the given card ids.
    Response::ResponseCode answer(Server_Player *player, const QList<int> &cardIds, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        QStringList keys;
        for (const int id : cardIds) {
            keys << QStringLiteral("c%1").arg(id);
        }
        return player->answerAltCostPay(*pending, keys, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The first game-log notice a command left in @p ges ("type: reason"), for a failure message.
    static QString firstNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            return QStringLiteral("%1: %2").arg(int(notice.notice_type())).arg(QString::fromStdString(notice.reason()));
        }
        return {};
    }
};

// COST-PAID-LKI: a spell's own sacrifice cost is a producer for the "if it was" branch of its effect chain.
TEST(T8469Support, SpellSacCostFeedsConditionDefinedSacrificed)
{
    EXPECT_TRUE(supported(QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Sorcery\n"
                                         "A:SP$ Draw | Cost$ Sac<1/Creature> | NumCards$ 1 | SubAbility$ DBGain\n"
                                         "SVar:DBGain:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ "
                                         "Artifact | LifeAmount$ 4\n")));
    // The `;` union selector (Hellish Sideswipe's `Artifact;Creature`) is a pick too.
    EXPECT_TRUE(supported(QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Sorcery\n"
                                         "A:SP$ Draw | Cost$ Sac<1/Artifact;Creature> | NumCards$ 1 | SubAbility$ "
                                         "DBGain\n"
                                         "SVar:DBGain:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ "
                                         "Artifact | LifeAmount$ 4\n")));
    // Without a sacrifice in the cost there is no producer.
    EXPECT_FALSE(supported(QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Sorcery\n"
                                          "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBGain\n"
                                          "SVar:DBGain:DB$ GainLife | ConditionDefined$ Sacrificed | ConditionPresent$ "
                                          "Artifact | LifeAmount$ 4\n")));
}

// REDUCE-COST: a reduction that counts the ability's targets is still manual: the payer's board has no target facts.
TEST(T8469Support, ATargetDependentReduceCostStaysManual)
{
    const rules::CardScript parsed =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:R G W\nTypes:Creature Warrior\nPT:1/5\n"
                                                "A:AB$ Tap | Cost$ 2 G T | ValidTgts$ Creature | ReduceCost$ X\n"
                                                "SVar:X:AllTargeted$Valid Creature.powerLE3\n"));
    ASSERT_FALSE(parsed.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(parsed.faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("param:ReduceCost")));
}

TEST_F(T8469SacrificedAsASpellCostAndSelfTest, TheSpellSacrificeIsPickedAndTheArtifactBranchRuns)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gem = put(p, "Test Gem");
    ASSERT_NE(gem, nullptr);
    Server_Card *spell = put(p, "Test Sac Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    GameEventStorage castEvents;
    const Paid castPaid = pay(p, spell, castEvents);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "code=" << int(castPaid.code) << " hasResponse=" << castPaid.hasResponse
                               << " response=" << castPaid.response.ShortDebugString();
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, gem->getId());

    GameEventStorage payEvents;
    ASSERT_EQ(answer(p, {gem->getId()}, payEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(gem->getId()), nullptr);
    ASSERT_NE(zone(p, ZoneNames::GRAVE)->getCard(gem->getId()), nullptr);

    const int life = p->getLifeTotal();
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    ASSERT_TRUE(spell->getPaidSacrificed().has_value()) << "the paid card is recorded on the spell";
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk) << firstNotice(resolveEvents).toStdString();
    EXPECT_EQ(p->getLifeTotal(), life + 4) << "the sacrificed permanent was an artifact";
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + 1);
}

TEST_F(T8469SacrificedAsASpellCostAndSelfTest, ANonArtifactSacrificeSkipsTheArtifactBranch)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, "Test Sac Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    GameEventStorage castEvents;
    pay(p, spell, castEvents);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(answer(p, {bear->getId()}, payEvents), Response::RespOk);
    ASSERT_NE(zone(p, ZoneNames::GRAVE)->getCard(bear->getId()), nullptr);

    const int life = p->getLifeTotal();
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life) << "the sacrificed permanent was no artifact";
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + 1);
}

TEST_F(T8469SacrificedAsASpellCostAndSelfTest, UndoBringsBackTheSpellsSacrifice)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gem = put(p, "Test Gem");
    ASSERT_NE(gem, nullptr);
    Server_Card *spell = put(p, "Test Sac Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    GameEventStorage ges;
    pay(p, spell, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, {gem->getId()}, ges), Response::RespOk);
    ASSERT_TRUE(spell->getPaidSacrificed().has_value());
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(gem->getId()), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(gem->getId()), nullptr);
    EXPECT_FALSE(spell->getPaidSacrificed().has_value());
}

TEST_F(T8469SacrificedAsASpellCostAndSelfTest, NoCandidateIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Sac Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges);
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(T8469SacrificedAsASpellCostAndSelfTest, AConditionWithNoProducerStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Gem"), nullptr);
    Server_Card *spell = put(p, "Test No Sac", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    // No sacrifice was recorded, so the server never guesses the "if it was" branch: the resolve stays manual.
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resolveEvents;
    EXPECT_EQ(resolve(p, spell, resolveEvents), Response::RespContextError);
    EXPECT_TRUE(firstNotice(resolveEvents).contains(QStringLiteral("condition can't be checked")))
        << firstNotice(resolveEvents).toStdString();
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand);
}

} // namespace
