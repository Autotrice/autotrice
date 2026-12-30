/** @file manifest_players_test.cpp
 *  @brief Manifest for other players and RememberManifested: Manifest for other players and RememberManifested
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
    {"oppmanifest", "Name:Test Opp Manifest\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | DefinedPlayer$ Opponent\n"},
    {"othermanifest",
     "Name:Test Other Manifest\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | DefinedPlayer$ Player.Other\n"},
    {"allmanifest", "Name:Test All Manifest\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | DefinedPlayer$ Player\n"},
    {"oppcounter", "Name:Test Opp Counter\nManaCost:2 U\nTypes:Sorcery\n"
                   "A:SP$ Manifest | DefinedPlayer$ Opponent | RememberManifested$ True | SubAbility$ DBPut\n"
                   "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Opp Manifest", "main");
    deck.addCard("Test Other Manifest", "main");
    deck.addCard("Test All Manifest", "main");
    deck.addCard("Test Opp Counter", "main");
    return deck.writeToString_Native().toStdString();
}

class ManifestPlayersTest : public ::testing::Test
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

QList<Server_Card *> faceDownOf(Server_Player *p)
{
    QList<Server_Card *> out;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getFaceDown()) {
            out.append(c);
        }
    }
    return out;
}

int deckSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::DECK)->getCards().size();
}

TEST_F(ManifestPlayersTest, OpponentManifestsForEachOpponentAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Opp Manifest", ZoneNames::STACK);
    const int d0 = deckSize(players[0]);
    const int d1 = deckSize(players[1]);
    const int d2 = deckSize(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(faceDownOf(players[1]).size(), 1);
    EXPECT_EQ(faceDownOf(players[2]).size(), 1);
    EXPECT_EQ(deckSize(players[0]), d0);
    EXPECT_EQ(deckSize(players[1]), d1 - 1);
    EXPECT_EQ(deckSize(players[2]), d2 - 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_TRUE(faceDownOf(players[2]).isEmpty());
    EXPECT_EQ(deckSize(players[1]), d1);
    EXPECT_EQ(deckSize(players[2]), d2);
}

TEST_F(ManifestPlayersTest, PlayerOtherManifestsForEachOpponentAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Other Manifest", ZoneNames::STACK);
    const int d1 = deckSize(players[1]);
    const int d2 = deckSize(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(faceDownOf(players[1]).size(), 1);
    EXPECT_EQ(faceDownOf(players[2]).size(), 1);
    EXPECT_EQ(deckSize(players[1]), d1 - 1);
    EXPECT_EQ(deckSize(players[2]), d2 - 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_TRUE(faceDownOf(players[2]).isEmpty());
    EXPECT_EQ(deckSize(players[1]), d1);
    EXPECT_EQ(deckSize(players[2]), d2);
}

TEST_F(ManifestPlayersTest, PlayerManifestsForEveryone)
{
    startGame();
    Server_Card *spell = put(players[0], "Test All Manifest", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(faceDownOf(p).size(), 1);
    }
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_TRUE(faceDownOf(p).isEmpty());
    }
}

TEST_F(ManifestPlayersTest, RememberManifestedLetsALaterLinkReadTheCards)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Opp Counter", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i : {1, 2}) {
        const QList<Server_Card *> down = faceDownOf(players[i]);
        ASSERT_EQ(down.size(), 1);
        EXPECT_EQ(down[0]->getCounter(down[0]->counterIdForType("+1/+1")), 1);
    }
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_TRUE(faceDownOf(players[2]).isEmpty());
}

} // namespace
