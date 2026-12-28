/** @file discover_remember_test.cpp
 *  @brief Discover RememberDiscovered$: the discovered card is remembered, and a Token link reads its mana value
 *         (10 minus it) before the Cleanup forgets it. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    {"lode", "Name:Test Lode\nManaCost:6\nTypes:Sorcery\n"
             "A:SP$ Discover | Num$ 10 | RememberDiscovered$ True | SubAbility$ DBToken\n"
             "SVar:DBToken:DB$ Token | ConditionDefined$ Remembered | ConditionPresent$ Card.cmcLT10 | "
             "ConditionCompare$ GE1 | TokenAmount$ X | TokenScript$ c_a_treasure_sac | TokenTapped$ True | "
             "SubAbility$ DBCleanup\nSVar:X:Remembered$CardManaCost/NMinus.10\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"six", "Name:Test Six\nManaCost:4 G G\nTypes:Creature Wurm\nPT:6/6\n"},
    {"ten", "Name:Test Ten\nManaCost:10\nTypes:Creature Wurm\nPT:10/10\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Lode", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Six", "main");
        deck.addCard("Test Ten", "main");
        deck.addCard("Test Cheap", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiscoverRememberTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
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

    static Server_Card *moveToStack(Server_Player *player, const QString &name)
    {
        return put(player, name, ZoneNames::STACK);
    }

    /// Puts a card called names[i] at library index i, for each i in turn.
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int treasures(Server_Player *player, bool tappedOnly = false)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_treasure_sac") && (!tappedOnly || card->getTapped()) ? 1
                                                                                                                   : 0;
        }
        return n;
    }

    /// Casts the lode with the top of the library set to @p top, answers the prompt with @p option (0 cast, 1 hand).
    void discover(const QStringList &top, unsigned option)
    {
        Server_Card *spell = moveToStack(players[0], "Test Lode");
        ASSERT_NE(spell, nullptr);
        arrange(players[0], top);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(pendingId(), 0u);
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], pendingId(), option, done), Response::RespOk);
    }
};

TEST_F(DiscoverRememberTest, TreasuresEqualToTheGapWhenCast)
{
    startGame();
    discover({"Test Cheap", "Test Six"}, 0); // cheap is mana value 2 and found first
    EXPECT_EQ(treasures(players[0]), 8);
    EXPECT_EQ(treasures(players[0], true), 8);
}

TEST_F(DiscoverRememberTest, TreasuresWhenPutIntoHand)
{
    startGame();
    discover({"Test Six"}, 1);
    EXPECT_EQ(treasures(players[0]), 4);
    EXPECT_EQ(treasures(players[0], true), 4);
}

TEST_F(DiscoverRememberTest, NoTreasuresAtTenOrMore)
{
    startGame();
    discover({"Test Ten"}, 1);
    EXPECT_EQ(treasures(players[0]), 0);
}

TEST_F(DiscoverRememberTest, UndoRemovesTheTreasuresAndRestoresTheLibrary)
{
    startGame();
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size() - 1; // the lode leaves it
    discover({"Test Six"}, 1);
    ASSERT_EQ(treasures(players[0]), 4);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(treasures(players[0]), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(DiscoverRememberTest, AutomationOffMakesNothing)
{
    startGame(false, false);
    Server_Card *spell = moveToStack(players[0], "Test Lode");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(treasures(players[0]), 0);
}

} // namespace
