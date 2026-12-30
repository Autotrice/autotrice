/** @file t8_1018_convoke_colorless_pip_test.cpp
 *  @brief A convoked creature pays generic mana or a pip of its colour, never a {C} pip: {C} is paid only with
 *         colourless mana (CR 107.4c), and convoke taps a creature for a coloured pip of its colour or for generic
 *         mana (CR 702.51a), which a colourless creature has none of.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class LowestRng : public RNG_Abstract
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
    {"convoker", "Name:Test Convoker\nManaCost:2 W\nTypes:Instant\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    {"seer", "Name:Test Seer\nManaCost:2 C\nTypes:Instant\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    {"cspell", "Name:Test Seed\nManaCost:C\nTypes:Instant\nK:Convoke\nA:SP$ Draw | NumCards$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:2 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"knight", "Name:Test Knight\nManaCost:W\nTypes:Creature Human Knight\nPT:1/1\n"},
    {"gold", "Name:Test Gold\nManaCost:W G\nTypes:Creature Elf Knight\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name : {"Test Convoker", "Test Seer", "Test Seed", "Test Plain", "Test Bear", "Test Knight",
                             "Test Gold", "Test Golem", "Test Rock"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;           ///< card ids to tap (ability 0)
    QList<QString> sourceChoice;  ///< one choice per source, empty for none
    QList<int> convoke;           ///< creatures to tap to convoke
    QList<QString> convokeChoice; ///< one colour letter per creature, empty for the server's pick
};

class ConvokeColorlessPipTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(commander));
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        c->setCount(value);
        ASSERT_EQ(c->getCount(), value);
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
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        for (int i = 0; i < p.convoke.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.convoke[i]);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
            if (!p.convokeChoice.value(i).isEmpty()) {
                source->add_choice(p.convokeChoice[i].toStdString());
            }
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

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(ConvokeColorlessPipTest, ACreatureCannotPayAColourlessPip)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Seer", ZoneNames::STACK);
    Server_Card *golem1 = put(p, "Test Golem");
    Server_Card *golem2 = put(p, "Test Golem");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(spell && golem1 && golem2 && bear);
    GameEventStorage ges;
    // {2}{C}: three creatures can pay only the {2}; the {C} stays unpaid and nothing is tapped.
    const QStringList pools = {"w", "u", "b", "r", "g", "x"};
    QList<int> before;
    for (const QString &name : pools) {
        before.append(pool(p, name));
    }
    Paid paid = pay(p, spell, ges, Pay{.convoke = {golem1->getId(), golem2->getId(), bear->getId()}});
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_FALSE(paid.response.paid());
    // The only issue is the one {C} the creatures can't pay.
    ASSERT_EQ(paid.response.issues_size(), 1);
    EXPECT_EQ(paid.response.issues(0), "the pool is 1 mana short");
    for (int i = 0; i < pools.size(); ++i) {
        EXPECT_EQ(pool(p, pools[i]), before[i]) << "mana spent from " << pools[i].toStdString();
    }
    EXPECT_EQ(spell->getZone(), zone(p, ZoneNames::STACK));
    EXPECT_FALSE(golem1->getTapped());
    EXPECT_FALSE(golem2->getTapped());
    EXPECT_FALSE(bear->getTapped());
    // Each convoked colourless creature adds one {C} unit to the pool: 1 held + 2 convoked = 3 {C}, which pays the {C}
    // pip with the held mana and the {2} with the creatures' units.
    setPool(p, "x", 1);
    paid = pay(p, spell, ges, Pay{.hasPayment = true, .c = 3, .convoke = {golem1->getId(), golem2->getId()}});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(golem1->getTapped());
    EXPECT_TRUE(golem2->getTapped());
    EXPECT_EQ(pool(p, "x"), 0);
    // Undo untaps both creatures and gives the pool back what it held.
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(golem1->getTapped());
    EXPECT_FALSE(golem2->getTapped());
    EXPECT_EQ(pool(p, "x"), 1);
}

TEST_F(ConvokeColorlessPipTest, ABareColourlessPipIsNotPaidByAConvokedCreatureAlone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Seed", ZoneNames::STACK);
    Server_Card *golem = put(p, "Test Golem");
    ASSERT_TRUE(spell && golem);
    GameEventStorage ges;
    // {C} with only a colourless creature to convoke: its unit pays generic only, so the pip stays unpaid.
    Paid paid = pay(p, spell, ges, Pay{.convoke = {golem->getId()}});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(golem->getTapped());
    // With a real {C} too, the creature is one tap too many (the pool alone pays), so nothing is tapped either. The
    // planner/check pair for that pool is pinned in mana_convert_spec_test.cpp.
    setPool(p, "x", 1);
    paid = pay(p, spell, ges, Pay{.convoke = {golem->getId()}});
    EXPECT_FALSE(golem->getTapped());
}

TEST_F(ConvokeColorlessPipTest, ACreatureStillPaysGenericAndItsOwnColour)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Convoker", ZoneNames::STACK);
    Server_Card *knight = put(p, "Test Knight");
    Server_Card *golem1 = put(p, "Test Golem");
    Server_Card *golem2 = put(p, "Test Golem");
    ASSERT_TRUE(spell && knight && golem1 && golem2);
    GameEventStorage ges;
    // {2}{W}: the white creature pays {W}, the colourless ones pay the generic {2}.
    Paid paid = pay(p, spell, ges, Pay{.convoke = {knight->getId(), golem1->getId(), golem2->getId()}});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(knight->getTapped());
    EXPECT_TRUE(golem1->getTapped());
    EXPECT_TRUE(golem2->getTapped());
}

} // namespace
