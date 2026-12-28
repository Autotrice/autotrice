/** @file named_card_readers_test.cpp
 *  @brief E7: Effects and statics that read the named card: E7: Effects and statics that read the named card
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Test Bear | SubAbility$ DBD\n"
                "SVar:DBD:DB$ DestroyAll | ValidCards$ Card.NamedCard\n"
                "A:AB$ NameCard | Cost$ T | Defined$ You | ValidCards$ Card.cmcEQ3 | SubAbility$ DBD\n"
                "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Test Bear,Test Wolf | SubAbility$ DBD\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 2 ? "Test Sweeper" : i < 4 ? "Test Wolf" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NamedCardReadersTest : public ::testing::Test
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(NamedCardReadersTest, TheStoredNameSelectsWhatTheChainDestroysAndUndoRestoresIt)
{
    startGame();
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *wolf = put(players[1], "Test Wolf");
    ASSERT_NE(sweeper, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(wolf, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(sweeper->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, activated), Response::RespOk);
    GameEventStorage ges;
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
    const Response::ResponseCode rcode = players[0]->cmdResolveCard(resolveCmd, rc, ges);
    ASSERT_EQ(rcode, Response::RespOk);
    EXPECT_EQ(sweeper->getChosenName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // only the wolf is left
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QStringLiteral("Test Wolf"));
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(sweeper->getChosenName().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(NamedCardReadersTest, FreeNamingStaysManualAndChangesNothing)
{
    startGame();
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(sweeper, nullptr);
    ASSERT_NE(bear, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(sweeper->getId());
    act.set_ability_index(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(sweeper->getChosenName().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(NamedCardReadersTest, ANameNobodyBearsChangesNothing)
{
    startGame();
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *wolf = put(players[1], "Test Wolf");
    ASSERT_NE(sweeper, nullptr);
    ASSERT_NE(wolf, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(sweeper->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, activated), Response::RespOk);
    GameEventStorage ges;
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
    const Response::ResponseCode rcode = players[0]->cmdResolveCard(resolveCmd, rc, ges);
    ASSERT_EQ(rcode, Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // the wolf stays: never "every card"
}

TEST_F(NamedCardReadersTest, NothingIsDoneWithAutomationOff)
{
    startGame(false, false);
    Server_Card *sweeper = put(players[0], "Test Sweeper");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(sweeper, nullptr);
    ASSERT_NE(bear, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(sweeper->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

} // namespace
