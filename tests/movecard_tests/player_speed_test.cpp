/** @file player_speed_test.cpp
 *  @brief SPEED: "Start your engines!" gives speed 1; an opponent losing life raises it once per turn, up to 4
 *         (CR 702.179). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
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
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Grouped in movecard_suite (movecard_rng.cpp defines RNG_Abstract *rng).

namespace
{

// The first-player d20 roll-off gives seat 0 the highest roll; everything else is the lowest value.
class LowestRng : public RNG_Abstract
{
public:
    QList<int> d20 = {20, 1, 1};
    unsigned int rand(int min, int max) override
    {
        if (min == 1 && max == 20 && !d20.isEmpty()) {
            return static_cast<unsigned int>(d20.takeFirst());
        }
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    QList<Event_GameLogNotice> all;
    int count(Event_GameLogNotice::NoticeType type) const
    {
        int n = 0;
        for (const Event_GameLogNotice &notice : all) {
            n += notice.notice_type() == type ? 1 : 0;
        }
        return n;
    }
    QList<Event_GameLogNotice> ofType(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> result;
        for (const Event_GameLogNotice &notice : all) {
            if (notice.notice_type() == type) {
                result.append(notice);
            }
        }
        return result;
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"racer", "Name:Test Racer\nManaCost:2 R\nTypes:Creature Human Pilot\nPT:2/2\nK:Start your engines\n"},
    {"boost", "Name:Test Speed Boost\nManaCost:R\nTypes:Instant\nA:SP$ ChangeSpeed | Mode$ Increase | Defined$ You\n"},
    {"slow", "Name:Test Speed Slow\nManaCost:U\nTypes:Instant\nA:SP$ ChangeSpeed | Mode$ Decrease | Defined$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Racer", "Test Speed Boost", "Test Speed Slow"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerSpeedTest : public ::testing::Test
{
protected:
    static constexpr int kEndStep = 10;
    LowestRng testRng;
    ScriptServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    int playerCount = 2;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
        for (auto *ui : uis) {
            ui->all.clear();
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    /// Moves the card called @p name (from the library or the hand) of @p player into @p destination.
    static void put(Server_Player *player, const QString &name, const char *destination, bool faceDown = false)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(from == ZoneNames::DECK ? index : cards[index]->getId());
                if (faceDown) {
                    move.set_face_down(true);
                }
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, destination), 0, 0, faceDown),
                          Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }
};

TEST_F(PlayerSpeedTest, EnteringStartsSpeedAtOneAndLifeLossRaisesItOncePerTurn)
{
    startGame();
    EXPECT_EQ(players[0]->getSpeed(), 0);
    put(players[0], "Test Racer", ZoneNames::TABLE);
    EXPECT_EQ(players[0]->getSpeed(), 1);
    EXPECT_EQ(players[1]->getSpeed(), 0);
    GameEventStorage ges;
    players[0]->changeLife(-2, ges); // your own life loss does nothing
    EXPECT_EQ(players[0]->getSpeed(), 1);
    players[1]->changeLife(-3, ges);
    EXPECT_EQ(players[0]->getSpeed(), 2);
    players[1]->changeLife(-3, ges); // once on each of your turns
    EXPECT_EQ(players[0]->getSpeed(), 2);
    EXPECT_EQ(players[1]->getSpeed(), 0);
}

TEST_F(PlayerSpeedTest, SpeedRisesAgainOnTheOwnersNextTurn)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    GameEventStorage ges;
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 2);
    game->turn().nextTurn();
    game->turn().nextTurn();
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 3);
}

TEST_F(PlayerSpeedTest, UndoneRiseLetsTheTurnRaiseItAgain)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    GameEventStorage ges;
    players[1]->changeLife(-1, ges);
    ASSERT_EQ(players[0]->getSpeed(), 2);
    players[0]->setSpeed(1, ges); // what undoing the counter change does
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 2);
}

TEST_F(PlayerSpeedTest, CounterCommandLifeLossRaisesSpeedOncePerTurn)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    ASSERT_EQ(players[0]->getSpeed(), 1);
    GameEventStorage ges;
    Command_IncCounter inc;
    inc.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    inc.set_delta(-2);
    ASSERT_EQ(players[1]->cmdIncCounter(inc, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 2);
    Command_SetCounter set;
    set.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    set.set_value(players[1]->getLifeTotal() - 5);
    ASSERT_EQ(players[1]->cmdSetCounter(set, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 2); // once on each of your turns
    // Your own loss through the command path does nothing.
    inc.set_delta(-1);
    ASSERT_EQ(players[0]->cmdIncCounter(inc, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 2);
}

TEST_F(PlayerSpeedTest, SetCounterLifeLossRaisesSpeed)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    GameEventStorage ges;
    Command_SetCounter set;
    set.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    set.set_value(players[1]->getLifeTotal() - 1);
    ASSERT_EQ(players[1]->cmdSetCounter(set, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 2);
}

TEST_F(PlayerSpeedTest, CounterCommandUndoLetsTheTurnRaiseItAgain)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    GameEventStorage ges;
    players[1]->changeLife(-1, ges);
    ASSERT_EQ(players[0]->getSpeed(), 2);
    // Undoing the rise puts the speed counter back through the counter command.
    Command_SetCounter undo;
    for (const Server_Counter *counter : players[0]->getCounters()) {
        if (counter->getName() == QLatin1String("speed")) {
            undo.set_counter_id(counter->getId());
        }
    }
    undo.set_value(1);
    ASSERT_EQ(players[0]->cmdSetCounter(undo, rc, ges), Response::RespOk);
    ASSERT_EQ(players[0]->getSpeed(), 1);
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 2);
}

TEST_F(PlayerSpeedTest, StartYourEnginesKeepsExistingSpeed)
{
    startGame();
    GameEventStorage ges;
    players[0]->setSpeed(3, ges);
    put(players[0], "Test Racer", ZoneNames::TABLE);
    EXPECT_EQ(players[0]->getSpeed(), 3);
}

TEST_F(PlayerSpeedTest, NoSpeedMeansNoIncrease)
{
    startGame();
    GameEventStorage ges;
    players[1]->changeLife(-3, ges);
    EXPECT_EQ(players[0]->getSpeed(), 0);
}

TEST_F(PlayerSpeedTest, SpeedStopsAtMaxSpeed)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    GameEventStorage ges;
    players[0]->setSpeed(9, ges);
    EXPECT_EQ(players[0]->getSpeed(), 4);
    EXPECT_TRUE(players[0]->hasMaxSpeed());
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 4);
}

TEST_F(PlayerSpeedTest, FaceDownPermanentDoesNotStartSpeed)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE, /*faceDown=*/true);
    EXPECT_EQ(players[0]->getSpeed(), 0);
}

TEST_F(PlayerSpeedTest, DeletingSpeedCounterResetsSpeedCounterId)
{
    startGame();
    put(players[0], "Test Racer", ZoneNames::TABLE);
    ASSERT_EQ(players[0]->getSpeed(), 1);

    int speedId = -1;
    for (const Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("speed")) {
            speedId = c->getId();
            break;
        }
    }
    ASSERT_NE(speedId, -1);

    GameEventStorage ges;
    Command_DelCounter del;
    del.set_counter_id(speedId);
    ASSERT_EQ(players[0]->cmdDelCounter(del, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 0);

    // Creating a new counter reuses the freed id; it must not be treated as the speed counter.
    Command_CreateCounter create;
    create.set_counter_name("energy");
    create.set_value(3);
    create.set_radius(20);
    ASSERT_EQ(players[0]->cmdCreateCounter(create, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 0);

    // Starting speed again creates a separate speed counter without clobbering the energy counter.
    players[0]->startYourEngines(ges);
    EXPECT_EQ(players[0]->getSpeed(), 1);
    const Server_Counter *energy = nullptr;
    for (const Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("energy")) {
            energy = c;
            break;
        }
    }
    ASSERT_NE(energy, nullptr);
    EXPECT_EQ(energy->getCount(), 3);
}

TEST_F(PlayerSpeedTest, ChangeSpeedIncreaseFromZeroUndoRemovesCounter)
{
    startGame();
    ASSERT_EQ(players[0]->getSpeed(), 0);
    put(players[0], "Test Speed Boost", ZoneNames::STACK);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(players[0]->getSpeed(), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 0);
    for (const Server_Counter *c : players[0]->getCounters()) {
        EXPECT_NE(c->getName(), QLatin1String("speed"));
    }
}

TEST_F(PlayerSpeedTest, ChangeSpeedDecreaseUndoRestoresAndRefusesAfterEdit)
{
    startGame();
    GameEventStorage ges;
    players[0]->setSpeed(2, ges);
    put(players[0], "Test Speed Slow", ZoneNames::STACK);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(players[0]->getSpeed(), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 2);

    // Resolving the spell that undo returned to the stack and editing speed afterwards must still refuse undo.
    spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    resolve.set_card_id(spell->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(players[0]->getSpeed(), 1);
    players[0]->setSpeed(3, ges);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespContextError);
    EXPECT_EQ(players[0]->getSpeed(), 3);
}

} // namespace
