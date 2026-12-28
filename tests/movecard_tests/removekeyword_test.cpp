/** @file removekeyword_test.cpp
 *  @brief Continuous RemoveKeyword$: Continuous RemoveKeyword$
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_eval_cache.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"trampler", "Name:Test Trampler\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\nK:Trample\nK:First Strike\n"},
    {"suppressor",
     "Name:Test Suppressor\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | Description$ Opponents' creatures "
     "lose trample.\n"},
    // t8-316: one line that grants a keyword and removes another (Sky Tether's shape, on opponents' creatures)
    {"swapper", "Name:Test Swapper\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddKeyword$ Defender | RemoveKeyword$ Trample\n"},
    {"granter",
     "Name:Test Granter\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddKeyword$ Trample | Description$ Opponents' creatures "
     "have trample.\n"},
    {"granter2",
     "Name:Test Granter Two\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddKeyword$ Trample | Description$ Opponents' creatures "
     "have trample.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Trampler", "main");
        deck.addCard("Test Suppressor", "main");
        deck.addCard("Test Swapper", "main");
        deck.addCard("Test Granter", "main");
        deck.addCard("Test Granter Two", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RemovekeywordTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(RemovekeywordTest, OpponentsCreaturesLoseOnlyTheNamedKeyword)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Trampler");
    Server_Card *theirs = put(players[1], "Test Trampler");
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, theirs).contains("Trample"));
    Server_Card *suppressor = put(players[0], "Test Suppressor");
    ASSERT_NE(suppressor, nullptr);
    const QStringList opp = combatKeywordsOf(server.library, theirs);
    EXPECT_FALSE(opp.contains("Trample"));
    EXPECT_TRUE(opp.contains("First Strike"));
    EXPECT_TRUE(combatKeywordsOf(server.library, mine).contains("Trample"));
}

TEST_F(RemovekeywordTest, KeywordReturnsWhenTheStaticLeaves)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Trampler");
    Server_Card *suppressor = put(players[0], "Test Suppressor");
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(suppressor, nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("Trample"));
    CardToMove move;
    move.set_card_id(suppressor->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(combatKeywordsOf(server.library, theirs).contains("Trample"));
}

// t8-316: the grant half and the removal half of one line both apply, and both end with the static.
TEST_F(RemovekeywordTest, AddKeywordBesideRemoveKeywordBothApply)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Trampler");
    ASSERT_NE(theirs, nullptr);
    Server_Card *swapper = put(players[0], "Test Swapper");
    ASSERT_NE(swapper, nullptr);
    const QStringList opp = combatKeywordsOf(server.library, theirs);
    EXPECT_TRUE(opp.contains("Defender"));
    EXPECT_FALSE(opp.contains("Trample"));
    EXPECT_TRUE(opp.contains("First Strike"));
    CardToMove move;
    move.set_card_id(swapper->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    const QStringList after = combatKeywordsOf(server.library, theirs);
    EXPECT_FALSE(after.contains("Defender"));
    EXPECT_TRUE(after.contains("Trample"));
}

// CR 613.7: an AddKeyword$ static newer than a RemoveKeyword$ static survives it; an older one is removed.
TEST_F(RemovekeywordTest, NewerContinuousGrantSurvivesAnOlderRemoval)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(put(players[0], "Test Suppressor"), nullptr);
    ASSERT_NE(put(players[0], "Test Granter"), nullptr);
    bool unknown = false;
    EXPECT_TRUE(combatKeywordsOf(server.library, theirs, &unknown).contains("Trample"));
    EXPECT_FALSE(unknown);
}

TEST_F(RemovekeywordTest, OlderContinuousGrantIsRemovedByANewerRemoval)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(put(players[0], "Test Granter"), nullptr);
    ASSERT_NE(put(players[0], "Test Suppressor"), nullptr);
    bool unknown = false;
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs, &unknown).contains("Trample"));
    EXPECT_FALSE(unknown);
}

// CR 613.7 under a BoardEvalScope: a newer grant of a keyword an older grant already gave still keeps its timestamp.
TEST_F(RemovekeywordTest, NewerGrantOfAnAlreadyGrantedKeywordSurvivesAMiddleRemovalInABoardScope)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(put(players[0], "Test Granter"), nullptr);
    ASSERT_NE(put(players[0], "Test Suppressor"), nullptr);
    ASSERT_NE(put(players[0], "Test Granter Two"), nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    bool unknown = false;
    EXPECT_TRUE(combatKeywordsOf(server.library, theirs, &unknown).contains("Trample"));
    EXPECT_FALSE(unknown);
}

// CR 707.9b, 613.1a: a copy's "except it has trample" is Layer 1, so a Layer 6 removal takes it whatever its age.
TEST_F(RemovekeywordTest, CopyExceptionKeywordIsTakenByAnOlderRemoval)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Suppressor"), nullptr);
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    CardRulesState::CopyMods mods = theirs->getCopyMods();
    mods.addKeywords = QStringList{QStringLiteral("Trample")};
    theirs->setCopyMods(mods);
    bool unknown = false;
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs, &unknown).contains("Trample"));
    EXPECT_FALSE(unknown);
}

TEST_F(RemovekeywordTest, AutomationOffLeavesKeywordsAlone)
{
    startGame(false, false);
    Server_Card *theirs = put(players[1], "Test Trampler");
    ASSERT_NE(put(players[0], "Test Suppressor"), nullptr);
    ASSERT_NE(theirs, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, theirs).contains("Trample"));
}

} // namespace
