/** @file remember_discard_draw_test.cpp
 *  @brief W23-6: RememberDiscardingPlayers, Draw.Remembered, and Destroy.RememberDestroyed.
 * Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    // Each player discards their hand; each player who really discarded draws two.
    {"reaper", "Name:Test Reaper\nManaCost:2 U\nTypes:Sorcery\n"
               "A:SP$ Discard | Defined$ Player | Mode$ Hand | RememberDiscardingPlayers$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 2 | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Destroy your creatures; gain 1 life for each one that really died.
    {"cull", "Name:Test Cull\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ Destroy | Defined$ Valid Creature.YouCtrl | RememberDestroyed$ True | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Reaper", "main");
    deck.addCard("Test Cull", "main");
    deck.addCard("Test Golem", "main");
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RememberDiscardDrawTest : public ::testing::Test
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

int handSize(Server_Player *player)
{
    return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
}

/// Moves the top @p n library cards into the hand (a new game starts with empty hands).
void deal(Server_Player *player, int n)
{
    for (int i = 0; i < n; ++i) {
        CardToMove move;
        move.set_card_id(0); // the library addresses cards by position
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::DECK), {&move},
                                   player->getZones().value(ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
}

int graveSize(Server_Player *player)
{
    return int(player->getZones().value(ZoneNames::GRAVE)->getCards().size());
}

TEST_F(RememberDiscardDrawTest, OnlyPlayersWhoDiscardedDrawAndAnEmptyHandDoesNot)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Reaper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    deal(players[0], 3); // player C is left with an empty hand
    deal(players[1], 4);
    ASSERT_EQ(handSize(players[2]), 0);
    const int graveBefore = graveSize(players[1]);
    const int handB = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(handSize(players[1]), 2);
    EXPECT_EQ(handSize(players[2]), 0); // nothing discarded, so not remembered, so no draw
    EXPECT_EQ(graveSize(players[1]), graveBefore + handB);
}

TEST_F(RememberDiscardDrawTest, UndoRestoresDiscardsAndDraws)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Reaper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    deal(players[0], 3);
    deal(players[1], 4);
    deal(players[2], 2);
    const int handA = handSize(players[0]);
    const int handB = handSize(players[1]);
    const int handC = handSize(players[2]);
    const int graveB = graveSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(handSize(players[1]), 2);
    ASSERT_EQ(handSize(players[2]), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), handA);
    EXPECT_EQ(handSize(players[1]), handB);
    EXPECT_EQ(handSize(players[2]), handC);
    EXPECT_EQ(graveSize(players[1]), graveB);
}

TEST_F(RememberDiscardDrawTest, AutomationOffChangesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Reaper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    deal(players[1], 4);
    const int handB = handSize(players[1]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(handSize(players[1]), handB);
}

TEST_F(RememberDiscardDrawTest, DestroyRememberDestroyedCountsOnlyCardsThatDiedAndUndoes)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *golem = put(players[0], "Test Golem");
    ASSERT_NE(golem, nullptr);
    Server_Card *spell = put(players[0], "Test Cull", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1); // the indestructible golem stays
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
