/** @file radiation_villainous_test.cpp
 *  @brief W23-8: api:Radiation puts radiation counters on players (caster by default, `Opponent` and
 *  `Player.Opponent` forms). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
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
    {"fallout", "Name:Test Fallout\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Radiation | Defined$ Player.Opponent | Num$ 2\n"},
    {"fallout2", "Name:Test Fallout Two\nManaCost:2 B\nTypes:Sorcery\n"
                 "A:SP$ Radiation | Defined$ Opponent | Num$ 2\n"},
    {"selfrad", "Name:Test Selfrad\nManaCost:B\nTypes:Sorcery\nA:SP$ Radiation | Num$ 3\n"},
    // #3594: cards that count rad counters: yours, and everyone's.
    {"radlife", "Name:Test Radlife\nManaCost:G\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ X\n"
                "SVar:X:Count$YourCountersRAD\n"},
    {"radcensus", "Name:Test Radcensus\nManaCost:G\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ X\n"
                  "SVar:X:PlayerCountPlayers$Counters.RAD\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Fallout", "main");
        deck.addCard("Test Fallout Two", "main");
        deck.addCard("Test Selfrad", "main");
        deck.addCard("Test Radlife", "main");
        deck.addCard("Test Radcensus", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RadiationVillainousTest : public ::testing::Test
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

static int radiation(const Server_Player *p)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName().compare("Radiation", Qt::CaseInsensitive) == 0) {
            return counter->getCount();
        }
    }
    return -1;
}

TEST_F(RadiationVillainousTest, RadiationGoesOnTheCasterCreatedOnFirstUseAndUndoes)
{
    startGame();
    EXPECT_EQ(radiation(players[0]), -1);
    Server_Card *spell = put(players[0], "Test Selfrad", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), 3);
    EXPECT_EQ(radiation(players[1]), -1);
    Server_Card *second = put(players[0], "Test Selfrad", ZoneNames::STACK);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], second, again), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), 6); // the same counter, not a second one
    ASSERT_EQ(undoResolve(players[0], again), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), 3);
    GameEventStorage back;
    ASSERT_EQ(undoResolve(players[0], back), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), 0);
}

TEST_F(RadiationVillainousTest, RadiationGoesOnEachOpponent)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Fallout", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), -1);
    EXPECT_EQ(radiation(players[1]), 2);
    EXPECT_EQ(radiation(players[2]), 2);
    GameEventStorage back;
    ASSERT_EQ(undoResolve(players[0], back), Response::RespOk);
    EXPECT_EQ(radiation(players[1]), 0);
    EXPECT_EQ(radiation(players[2]), 0);
}

TEST_F(RadiationVillainousTest, RadiationOpponentFormGoesOnEachOpponent)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Fallout Two", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(radiation(players[0]), -1);
    EXPECT_EQ(radiation(players[1]), 2);
    EXPECT_EQ(radiation(players[2]), 2);
}

static int life(const Server_Player *p)
{
    return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

// #3594: the server names the counter "Radiation" and scripts count `RAD`: both are the same counter.
TEST_F(RadiationVillainousTest, CardsCountTheRadCountersPlayersGotAndUndo)
{
    startGame();
    const int before = life(players[0]);
    GameEventStorage self;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Selfrad", ZoneNames::STACK), self), Response::RespOk);
    GameEventStorage opponents;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Fallout", ZoneNames::STACK), opponents), Response::RespOk);
    ASSERT_EQ(radiation(players[0]), 3);
    ASSERT_EQ(radiation(players[1]), 2);
    ASSERT_EQ(radiation(players[2]), 2);

    GameEventStorage mine;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Radlife", ZoneNames::STACK), mine), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
    GameEventStorage everyone;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Radcensus", ZoneNames::STACK), everyone), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3 + 7);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // the count over everyone
    EXPECT_EQ(life(players[0]), before + 3);
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // the count of mine
    EXPECT_EQ(life(players[0]), before);
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // the opponents' rad counters
    EXPECT_EQ(radiation(players[1]), 0);

    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Radcensus", ZoneNames::STACK), again), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3); // only mine are left to count
}

TEST_F(RadiationVillainousTest, ACounterMadeByHandAsRadIsTheSameCounter)
{
    startGame();
    Command_CreateCounter create;
    create.set_counter_name("Rad");
    create.set_value(1);
    ResponseContainer rc(0);
    GameEventStorage made;
    ASSERT_EQ(players[0]->cmdCreateCounter(create, rc, made), Response::RespOk);
    const Server_Counter *rad = players[0]->getCounters().last();
    ASSERT_EQ(rad->getName(), QStringLiteral("Rad"));

    GameEventStorage self;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Selfrad", ZoneNames::STACK), self), Response::RespOk);
    EXPECT_EQ(rad->getCount(), 4);
    EXPECT_EQ(radiation(players[0]), -1); // no second counter
    const int before = life(players[0]);
    GameEventStorage mine;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Radlife", ZoneNames::STACK), mine), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 4);
}

} // namespace
