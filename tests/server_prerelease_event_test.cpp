/** @file server_prerelease_event_test.cpp
 *  @brief The prerelease event lobby: host pairs Swiss rounds, each table gets a match game (cockatrice-commander#720).
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_game.h"
#include "libcockatrice/protocol/pb/event_prerelease.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_prerelease_event.h"
#include "server_protocolhandler.h"
#include "server_room.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QSemaphore>
#include <QSet>
#include <QString>
#include <QTemporaryDir>
#include <QThread>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>
#include <vector>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class FakeServer : public Server
{
public:
    explicit FakeServer(Server_DatabaseInterface *db)
    {
        setDatabaseInterface(db);
    }
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
};

class EventHandler : public Server_ProtocolHandler
{
public:
    EventHandler(Server *_server, Server_DatabaseInterface *_db) : Server_ProtocolHandler(_server, _db)
    {
    }
    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }

    Response::ResponseCode lastResponseCode = Response::RespNothing;
    QList<Event_PrereleasePairings> pairings;
    QList<Event_PrereleaseStandings> standings;
    QList<bool> tradingWindows;
    /// When set, the next game event container releases @c parked and then waits on this semaphore: it lets a test
    /// park a host command inside the event's critical section.
    QSemaphore *parkUntilReleased = nullptr;
    QSemaphore *parked = nullptr;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::GAME_EVENT_CONTAINER) {
            if (QSemaphore *release = parkUntilReleased) {
                parkUntilReleased = nullptr;
                if (parked) {
                    parked->release();
                }
                release->acquire();
            }
        }
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponseCode = item.response().response_code();
        } else if (item.message_type() == ServerMessage::GAME_EVENT_CONTAINER) {
            for (const GameEvent &event : item.game_event_container().event_list()) {
                if (event.HasExtension(Event_PrereleasePairings::ext)) {
                    pairings.append(event.GetExtension(Event_PrereleasePairings::ext));
                }
                if (event.HasExtension(Event_PrereleaseStandings::ext)) {
                    standings.append(event.GetExtension(Event_PrereleaseStandings::ext));
                }
                if (event.HasExtension(Event_PrereleaseTradingWindow::ext)) {
                    tradingWindows.append(event.GetExtension(Event_PrereleaseTradingWindow::ext).open());
                }
            }
        }
    }
};

class PrereleaseEventTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    QTemporaryDir storeDir;
    int nextCmdId = 1;
    std::vector<std::unique_ptr<EventHandler>> players; // players[0] is the host
    std::unique_ptr<EventHandler> outsider;

    void SetUp() override
    {
        ASSERT_TRUE(storeDir.isValid());
        server.getPrereleaseStore().setPath(storeDir.filePath("prerelease-events.json"));
        const QStringList names{"host", "p2", "p3", "p4", "p5", "outsider"};
        for (int i = 0; i < names.size(); ++i) {
            ServerInfo_User user;
            user.set_name(names.at(i).toStdString());
            user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
            user.set_id(i + 1);
            db.addUser(user);
        }
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
        for (int i = 0; i < 5; ++i) {
            players.push_back(std::make_unique<EventHandler>(&server, &db));
            login(*players.back(), names.at(i));
        }
        outsider = std::make_unique<EventHandler>(&server, &db);
        login(*outsider, "outsider");
    }

    void TearDown() override
    {
        delete room; // drop the games while the handlers are alive
        room = nullptr;
    }

    Response::ResponseCode send(EventHandler &h, CommandContainer &cont)
    {
        cont.set_cmd_id(nextCmdId++);
        h.processCommandContainer(cont);
        return h.lastResponseCode;
    }

    void login(EventHandler &h, const QString &name)
    {
        CommandContainer cont;
        Command_Login cmd;
        cmd.set_user_name(name.toStdString());
        cont.add_session_command()->MutableExtension(Command_Login::ext)->CopyFrom(cmd);
        ASSERT_EQ(send(h, cont), Response::RespOk);
        CommandContainer joinRoom;
        Command_JoinRoom jr;
        jr.set_room_id(1);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->CopyFrom(jr);
        ASSERT_EQ(send(h, joinRoom), Response::RespOk);
    }

    int
    createLobby(bool commander = false, int rounds = 0, int podSize = 0, int roundMinutes = 0, const QString &code = {})
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description(commander ? "Fracture sealed commander" : "Fracture prerelease");
        cmd.set_max_players(2);        // ignored: a lobby has no cap
        cmd.set_commander_rules(true); // ignored: an event lobby is not a Commander game itself
        cmd.set_prerelease_event(true);
        if (commander) {
            cmd.set_sealed_commander(true);
        }
        if (rounds > 0) {
            cmd.set_event_rounds(rounds);
        }
        if (podSize > 0) {
            cmd.set_event_pod_size(podSize);
        }
        if (roundMinutes > 0) {
            cmd.set_event_round_minutes(roundMinutes);
        }
        if (!code.isEmpty()) {
            cmd.set_event_resume_code(code.toStdString());
        }
        cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        EXPECT_EQ(send(*players[0], cont), Response::RespOk);
        return room->getGames().lastKey();
    }

    Response::ResponseCode join(EventHandler &h, int gameId, bool spectator = false)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_JoinGame cmd;
        cmd.set_game_id(gameId);
        cmd.set_spectator(spectator);
        cont.add_room_command()->MutableExtension(Command_JoinGame::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    Response::ResponseCode leaveGame(EventHandler &h, int gameId)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        cont.set_game_id(gameId);
        cont.add_game_command()->MutableExtension(Command_LeaveGame::ext);
        return send(h, cont);
    }

    /// Empties the lobby and deletes it, so its resume code is free again.
    void closeLobby(const QList<EventHandler *> &seated, int gameId)
    {
        for (EventHandler *h : seated) { // the host last: with no players left the game closes
            EXPECT_EQ(leaveGame(*h, gameId), Response::RespOk);
        }
        // The lobby deletes itself from its event loop, and tests have none: drain it by hand.
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (Server_Game *game = room->getGames().value(gameId)) {
            delete game;
        }
        EXPECT_FALSE(room->getGames().contains(gameId));
    }

    Response::ResponseCode nextRound(EventHandler &h, int eventId)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_PrereleaseNextRound cmd;
        cmd.set_event_id(eventId);
        cont.add_room_command()->MutableExtension(Command_PrereleaseNextRound::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    int fullLobby()
    {
        const int lobby = createLobby();
        for (size_t i = 1; i < players.size(); ++i) {
            EXPECT_EQ(join(*players[i], lobby), Response::RespOk);
        }
        return lobby;
    }

    QStringList seatedIn(int gameId) const
    {
        QStringList names;
        Server_Game *game = room->getGames().value(gameId);
        if (game) {
            for (auto *participant : game->getParticipants()) {
                if (!participant->isSpectator()) {
                    names.append(QString::fromStdString(participant->getUserInfo()->name()));
                }
            }
        }
        names.sort();
        return names;
    }

    /// Parks a host command inside the event's mutex (the lobby's game event is sent while it is held), then checks
    /// that @p otherCall waits for the same mutex instead of reading hostName before it.
    void expectHostCheckUnderTheLock(const QSharedPointer<Server_PrereleaseEvent> &event,
                                     const std::function<Response::ResponseCode()> &otherCall)
    {
        QSemaphore parked;
        QSemaphore release;
        players[0]->parkUntilReleased = &release;
        players[0]->parked = &parked;

        Response::ResponseCode hostCode = Response::RespNothing;
        QThread *host =
            QThread::create([&event, &hostCode] { hostCode = event->setTradingWindow(QStringLiteral("host"), true); });
        host->start();
        const bool hostParked = parked.tryAcquire(1, 5000);
        EXPECT_TRUE(hostParked) << "the host command never reached the lobby";
        if (!hostParked) {
            release.release();
            host->wait();
            delete host;
            players[0]->parkUntilReleased = nullptr;
            players[0]->parked = nullptr;
            return;
        }

        QSemaphore done;
        Response::ResponseCode otherCode = Response::RespNothing;
        QThread *other = QThread::create([&otherCall, &otherCode, &done] {
            otherCode = otherCall();
            done.release();
        });
        other->start();
        const bool finishedWhileLocked = done.tryAcquire(1, 200);
        EXPECT_FALSE(finishedWhileLocked) << "the host check read hostName without the event mutex";

        release.release();
        if (!finishedWhileLocked) {
            done.acquire();
        }
        host->wait();
        other->wait();
        delete host;
        delete other;
        players[0]->parked = nullptr;

        EXPECT_EQ(hostCode, Response::RespOk);
        EXPECT_EQ(otherCode, Response::RespFunctionNotAllowed);
    }
};

TEST_F(PrereleaseEventTest, ALobbyHasNoCapNeverStartsAndAdvertisesItself)
{
    const int lobby = fullLobby();
    Server_Game *game = room->getGames().value(lobby);
    ASSERT_NE(game, nullptr);
    EXPECT_TRUE(game->isPrereleaseLobby());
    EXPECT_EQ(game->getMaxPlayers(), Server_PrereleaseEvent::kMaxPlayers);
    EXPECT_FALSE(game->getCommanderRules());
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_TRUE(info.prerelease_event());
    EXPECT_EQ(game->getLifecycleStrategy()->onGameStarting(game), Server_GameLifecycleStrategy::StartAction::Handled);
    EXPECT_FALSE(game->getGameStarted());
    EXPECT_TRUE(server.getPrereleasePools().hasEvent(lobby));
}

TEST_F(PrereleaseEventTest, OnlyTheHostPairsAndNeedsTwoPlayers)
{
    const int lobby = createLobby();
    EXPECT_EQ(nextRound(*players[0], lobby), Response::RespContextError); // alone in the lobby
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);
    EXPECT_EQ(nextRound(*players[1], lobby), Response::RespFunctionNotAllowed);
    EXPECT_EQ(nextRound(*players[0], lobby + 1000), Response::RespNameNotFound);
    EXPECT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    EXPECT_EQ(nextRound(*players[0], lobby), Response::RespContextError); // results first
}

TEST_F(PrereleaseEventTest, EachTableGetsAMatchGameOnlyItsPlayersMaySitIn)
{
    const int lobby = fullLobby();
    ASSERT_EQ(join(*outsider, lobby, true), Response::RespOk); // a spectator isn't paired
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);

    ASSERT_EQ(players[1]->pairings.size(), 1);
    const Event_PrereleasePairings &round1 = players[1]->pairings.first();
    EXPECT_EQ(round1.round(), 1u);
    EXPECT_EQ(round1.max_rounds(), 3u);
    ASSERT_EQ(round1.tables_size(), 3);
    QSet<QString> paired;
    int byes = 0;
    for (const auto &table : round1.tables()) {
        paired << QString::fromStdString(table.player_a());
        if (table.player_b().empty()) {
            ++byes;
            EXPECT_EQ(table.game_id(), -1);
            continue;
        }
        paired << QString::fromStdString(table.player_b());
        Server_Game *match = room->getGames().value(table.game_id());
        ASSERT_NE(match, nullptr);
        EXPECT_FALSE(table.has_result());
        QStringList expected{QString::fromStdString(table.player_a()), QString::fromStdString(table.player_b())};
        expected.sort();
        EXPECT_EQ(seatedIn(table.game_id()), expected); // both players are seated already
        EXPECT_EQ(match->getMaxPlayers(), 2);
        EXPECT_EQ(match->getStartingLifeTotal(), 20);
        EXPECT_FALSE(match->getCommanderRules());
        EXPECT_EQ(match->getPrereleaseEventId(), lobby);
        EXPECT_FALSE(match->isPrereleaseLobby());
        EXPECT_EQ(join(*outsider, table.game_id()), Response::RespContextError); // reserved seats
        EXPECT_EQ(join(*outsider, table.game_id(), true), Response::RespOk);     // watching is fine
    }
    EXPECT_EQ(byes, 1);
    EXPECT_EQ(paired.size(), 5);
    EXPECT_FALSE(paired.contains("outsider"));
    ASSERT_FALSE(players[1]->standings.isEmpty());
    EXPECT_EQ(players[1]->standings.last().standings_size(), 5);
}

TEST_F(PrereleaseEventTest, JoiningAfterTheStartGetsTheCurrentPairingsAndStandings)
{
    // Pairings and standings are broadcast only when they change, so a late or reconnecting arrival saw "waiting for
    // round 1". Joining the lobby now replays the latest of each.
    const int lobby = fullLobby();
    ASSERT_EQ(join(*outsider, lobby, true), Response::RespOk);
    EXPECT_TRUE(outsider->pairings.isEmpty()) << "nothing to replay before round 1";
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    ASSERT_EQ(outsider->pairings.size(), 1);

    // Kept with the other handlers, which outlive the room that still lists it as joined.
    players.push_back(std::make_unique<EventHandler>(&server, &db));
    EventHandler &late = *players.back();
    login(late, QStringLiteral("late"));
    ASSERT_EQ(join(late, lobby, true), Response::RespOk);
    ASSERT_EQ(late.pairings.size(), 1);
    EXPECT_EQ(late.pairings.first().round(), 1u);
    EXPECT_EQ(late.pairings.first().tables_size(), players[1]->pairings.first().tables_size());
    ASSERT_EQ(late.standings.size(), 1);
    EXPECT_EQ(late.standings.first().round(), 1u);
}

TEST_F(PrereleaseEventTest, FivePlayersPlayThreeRoundsWithStubbedResults)
{
    const int lobby = fullLobby();
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    unsigned state = 7;
    event->setRandom([&state](int bound) {
        state = state * 1103515245u + 12345u;
        return static_cast<int>((state >> 8) % static_cast<unsigned>(bound));
    });

    QSet<QString> byePlayers;
    for (int round = 1; round <= 3; ++round) {
        ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk) << "round " << round;
        const Event_PrereleasePairings &pairings = players[2]->pairings.last();
        ASSERT_EQ(static_cast<int>(pairings.round()), round);
        int tables = 0;
        for (const auto &table : pairings.tables()) {
            if (table.player_b().empty()) {
                EXPECT_FALSE(byePlayers.contains(QString::fromStdString(table.player_a()))) << "second bye";
                byePlayers << QString::fromStdString(table.player_a());
                continue;
            }
            ++tables;
            EXPECT_EQ(event->matchGameId(round, static_cast<int>(table.table())), table.game_id());
            // Stubbed match results until match games report their own (#721).
            ASSERT_TRUE(event->reportResult({QString::fromStdString(table.player_a()),
                                             QString::fromStdString(table.player_b()), 2, tables == 1 ? 0 : 1, 0}));
        }
        EXPECT_EQ(tables, 2);
        const Event_PrereleaseStandings &standings = players[3]->standings.last();
        EXPECT_EQ(static_cast<int>(standings.round()), round);
        EXPECT_EQ(standings.finished(), round == 3);
    }
    EXPECT_TRUE(event->finished());
    EXPECT_EQ(nextRound(*players[0], lobby), Response::RespContextError);

    const Event_PrereleaseStandings &final = players[4]->standings.last();
    ASSERT_EQ(final.standings_size(), 5);
    for (int i = 0; i < final.standings_size(); ++i) {
        EXPECT_EQ(final.standings(i).rank(), static_cast<unsigned>(i + 1));
        EXPECT_EQ(final.standings(i).matches_played(), 3u);
        if (i > 0) {
            EXPECT_GE(final.standings(i - 1).match_points(), final.standings(i).match_points());
        }
    }
    // 6 decided matches (3 points each) and 3 byes (3 points each).
    int total = 0;
    for (const auto &line : final.standings()) {
        total += static_cast<int>(line.match_points());
    }
    EXPECT_EQ(total, 27);
}

TEST_F(PrereleaseEventTest, SealedCommanderPlaysOneFortyLifeCommanderGamePerPod)
{
    const int lobby = createLobby(true);
    Server_Game *lobbyGame = room->getGames().value(lobby);
    ASSERT_NE(lobbyGame, nullptr);
    EXPECT_TRUE(lobbyGame->isSealedCommander());
    EXPECT_FALSE(lobbyGame->getCommanderRules()); // the lobby itself is not a Commander game
    for (size_t i = 1; i < players.size(); ++i) {
        ASSERT_EQ(join(*players[i], lobby), Response::RespOk);
    }

    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    ASSERT_TRUE(event->isCommanderSealed());
    const Event_PrereleasePairings &round1 = players[1]->pairings.first();
    ASSERT_EQ(round1.tables_size(), 2);
    for (const auto &table : round1.tables()) {
        ASSERT_GE(table.players_size(), 2);
        EXPECT_TRUE(table.player_a().empty());
        QStringList pod;
        for (const std::string &name : table.players()) {
            pod << QString::fromStdString(name);
        }
        Server_Game *match = room->getGames().value(table.game_id());
        ASSERT_NE(match, nullptr);
        EXPECT_EQ(match->getMaxPlayers(), pod.size());
        EXPECT_EQ(match->getStartingLifeTotal(), 40);
        EXPECT_TRUE(match->getCommanderRules());
        EXPECT_TRUE(match->isSealedCommander());
        EXPECT_EQ(match->getPrereleaseEventId(), lobby);
        ASSERT_TRUE(event->reportPodResult({pod, {pod.first()}, false}));
    }
    // Every pod reported: the round is closed and the host pairs the next one.
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    EXPECT_EQ(players[2]->pairings.last().round(), 2u);
}

TEST_F(PrereleaseEventTest, TheHostRecordsAPodWinnerOrADraw)
{
    const int lobby = createLobby(true);
    for (size_t i = 1; i < players.size(); ++i) {
        ASSERT_EQ(join(*players[i], lobby), Response::RespOk);
    }
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    const Event_PrereleasePairings &round1 = players[1]->pairings.first();
    ASSERT_EQ(round1.tables_size(), 2);

    const auto setResult = [this, lobby](int table, const QStringList &winners, bool draw) {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_PrereleaseSetResult cmd;
        cmd.set_event_id(lobby);
        cmd.set_round(1);
        cmd.set_table(table);
        cmd.set_agreed_draw(draw);
        for (const QString &winner : winners) {
            cmd.add_winners(winner.toStdString());
        }
        cont.add_room_command()->MutableExtension(Command_PrereleaseSetResult::ext)->CopyFrom(cmd);
        return send(*players[0], cont);
    };

    QStringList pod1;
    for (const std::string &name : round1.tables(0).players()) {
        pod1 << QString::fromStdString(name);
    }
    EXPECT_EQ(setResult(1, {pod1.at(1)}, false), Response::RespOk);
    EXPECT_EQ(setResult(2, {}, true), Response::RespOk);
    int winnerPoints = -1;
    for (const swiss::Standing &s : event->standings()) {
        if (s.name == pod1.at(1)) {
            winnerPoints = s.matchPoints;
        }
        if (s.name == pod1.at(0)) {
            EXPECT_EQ(s.matchPoints, 0);
        }
    }
    EXPECT_EQ(winnerPoints, 3);
    EXPECT_TRUE(players[1]->pairings.last().tables(0).has_result()); // the result re-sends the pairings
    // A name that isn't at the table is refused, and so is more than one winner (a pod has one winner, or a draw).
    EXPECT_EQ(setResult(1, {"outsider"}, false), Response::RespContextError);
    EXPECT_EQ(setResult(1, {pod1.at(0), pod1.at(1)}, false), Response::RespContextError);
}

TEST_F(PrereleaseEventTest, TheHostChoosesRoundsAndPodSize)
{
    const int lobby = createLobby(true, 2, 3);
    for (size_t i = 1; i < players.size(); ++i) {
        ASSERT_EQ(join(*players[i], lobby), Response::RespOk);
    }
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const Event_PrereleasePairings &round1 = players[1]->pairings.first();
    EXPECT_EQ(round1.max_rounds(), 2u);
    // Five players into pods of at most three: 3 + 2.
    ASSERT_EQ(round1.tables_size(), 2);
    for (const auto &table : round1.tables()) {
        EXPECT_LE(table.players_size(), 3);
    }
}

// #4682: only somebody seated in the event's lobby files a pool for it.
TEST_F(PrereleaseEventTest, AUserWithoutASeatCannotSubmitAPool)
{
    const int lobby = createLobby(false);
    CommandContainer cont;
    Command_PrereleasePoolSubmit cmd;
    cmd.set_event_id(lobby);
    cmd.add_card()->set_name("Grunt");
    cont.add_session_command()->MutableExtension(Command_PrereleasePoolSubmit::ext)->CopyFrom(cmd);
    send(*players[1], cont);
    QList<PrereleasePoolCard> pool;
    EXPECT_EQ(server.getPrereleasePools().fetch(lobby, "p2", "p2", pool), Server_PrereleasePools::Status::NoPool);
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);
    ASSERT_EQ(send(*players[1], cont), Response::RespOk);
    EXPECT_EQ(server.getPrereleasePools().fetch(lobby, "p2", "p2", pool), Server_PrereleasePools::Status::Ok);
}

TEST_F(PrereleaseEventTest, ThePairingsCarryTheRoundClock)
{
    const int lobby = createLobby(false, 0, 0, 30); // 30-minute rounds
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const Event_PrereleasePairings &round1 = players[1]->pairings.first();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    EXPECT_GE(round1.round_end_time(), now + 29 * 60);
    EXPECT_LE(round1.round_end_time(), now + 31 * 60);
}

TEST_F(PrereleaseEventTest, AnEventResumesByCodeWithItsPoolsAndStandings)
{
    const int first = createLobby(false, 0, 0, 0, "RES234");
    ASSERT_EQ(join(*players[1], first), Response::RespOk);
    CommandContainer cont;
    Command_PrereleasePoolSubmit cmd;
    cmd.set_event_id(first);
    cmd.add_card()->set_name("Grunt");
    cont.add_session_command()->MutableExtension(Command_PrereleasePoolSubmit::ext)->CopyFrom(cmd);
    ASSERT_EQ(send(*players[1], cont), Response::RespOk);

    // Play a round so the event has a recorded result to resume too.
    ASSERT_EQ(nextRound(*players[0], first), Response::RespOk);
    const Event_PrereleasePairings &round1 = players[1]->pairings.last();
    ASSERT_EQ(round1.tables_size(), 1);
    const QString winner = QString::fromStdString(round1.tables(0).player_a());
    const QSharedPointer<Server_PrereleaseEvent> firstEvent = room->getPrereleaseEvent(first);
    ASSERT_TRUE(firstEvent);
    ASSERT_TRUE(firstEvent->reportResult({winner, QString::fromStdString(round1.tables(0).player_b()), 2, 0, 0}));

    // The event is gone (server restarted, lobby closed): only then can its code be reopened.
    closeLobby({players[1].get(), players[0].get()}, first);

    // The host reopens the event by its code: pools and standings come back with it.
    const int second = createLobby(false, 0, 0, 0, "RES234");
    QList<PrereleasePoolCard> pool;
    ASSERT_EQ(server.getPrereleasePools().fetch(second, "p2", "p2", pool), Server_PrereleasePools::Status::Ok);
    ASSERT_EQ(pool.size(), 1);
    EXPECT_EQ(pool.first().name(), "Grunt");
    const QSharedPointer<Server_PrereleaseEvent> secondEvent = room->getPrereleaseEvent(second);
    ASSERT_TRUE(secondEvent);
    EXPECT_EQ(secondEvent->roundNumber(), 1);
    int winnerPoints = -1;
    for (const swiss::Standing &s : secondEvent->standings()) {
        if (s.name == winner) {
            winnerPoints = s.matchPoints;
        }
    }
    EXPECT_EQ(winnerPoints, 3);
    // A different code is a different event.
    const int third = createLobby(false, 0, 0, 0, "OTHER1");
    EXPECT_EQ(server.getPrereleasePools().fetch(third, "p2", "p2", pool), Server_PrereleasePools::Status::NoPool);
}

TEST_F(PrereleaseEventTest, TheClockEndsAnOpenRoundAsADraw)
{
    const int lobby = createLobby(true, 0, 0, 1); // one-minute rounds
    for (size_t i = 1; i < players.size(); ++i) {
        ASSERT_EQ(join(*players[i], lobby), Response::RespOk);
    }
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    QList<int> tableGames;
    for (const auto &table : players[1]->pairings.last().tables()) {
        if (table.players_size() > 1) {
            tableGames << table.game_id();
        }
    }
    ASSERT_FALSE(tableGames.isEmpty());
    QList<Server_Game *> podGames;
    for (const int id : tableGames) {
        podGames << room->getGames().value(id);
    }

    event->onRoundTimeUp(1);
    QCoreApplication::processEvents();
    for (const auto &table : players[1]->pairings.last().tables()) {
        if (table.players_size() > 1) {
            EXPECT_TRUE(table.has_result());
        }
    }
    for (Server_Game *game : podGames) {
        EXPECT_TRUE(game && game->isGameClosed()) << "the pod's game is closed";
    }
    for (const auto &s : event->standings()) {
        EXPECT_EQ(s.matchPoints, swiss::kDrawPoints);
    }
    EXPECT_EQ(nextRound(*players[0], lobby), Response::RespOk); // the round is over
}

TEST_F(PrereleaseEventTest, TheClockEndsAnOpen1v1RoundAsADraw)
{
    const int lobby = createLobby(false, 0, 0, 1);
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    const int game = players[1]->pairings.last().tables(0).game_id();
    ASSERT_GE(game, 0);
    Server_Game *tableGame = room->getGames().value(game);

    event->onRoundTimeUp(1);
    QCoreApplication::processEvents();
    EXPECT_TRUE(tableGame && tableGame->isGameClosed());
    EXPECT_TRUE(players[1]->pairings.last().tables(0).has_result());
    for (const auto &s : event->standings()) {
        EXPECT_EQ(s.matchPoints, swiss::kDrawPoints);
    }
}

TEST_F(PrereleaseEventTest, TheHostOpensTheTradingWindowForPoolUpdates)
{
    const int lobby = createLobby(false, 0, 0, 0, "TRADE1");
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);

    CommandContainer submitCont;
    Command_PrereleasePoolSubmit submit;
    submit.set_event_id(lobby);
    submit.add_card()->set_name("Grunt");
    submitCont.add_session_command()->MutableExtension(Command_PrereleasePoolSubmit::ext)->CopyFrom(submit);
    ASSERT_EQ(send(*players[1], submitCont), Response::RespOk);

    const auto window = [this, lobby](EventHandler &who, bool open) {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_PrereleaseTradingWindow cmd;
        cmd.set_event_id(lobby);
        cmd.set_open(open);
        cont.add_room_command()->MutableExtension(Command_PrereleaseTradingWindow::ext)->CopyFrom(cmd);
        return send(who, cont);
    };
    const auto update = [this, lobby](const QString &card) {
        CommandContainer cont;
        Command_PrereleasePoolUpdate cmd;
        cmd.set_event_id(lobby);
        cmd.add_card()->set_name(card.toStdString());
        cont.add_session_command()->MutableExtension(Command_PrereleasePoolUpdate::ext)->CopyFrom(cmd);
        return send(*players[1], cont);
    };

    EXPECT_EQ(update("Dragon"), Response::RespContextError);                // the window is closed
    EXPECT_EQ(window(*players[1], true), Response::RespFunctionNotAllowed); // only the host opens it
    ASSERT_EQ(window(*players[0], true), Response::RespOk);
    ASSERT_FALSE(players[1]->tradingWindows.isEmpty());
    EXPECT_TRUE(players[1]->tradingWindows.last());

    EXPECT_EQ(update("Dragon"), Response::RespOk);
    QList<PrereleasePoolCard> pool;
    ASSERT_EQ(server.getPrereleasePools().fetch(lobby, "p2", "p2", pool), Server_PrereleasePools::Status::Ok);
    ASSERT_EQ(pool.size(), 1);
    EXPECT_EQ(pool.first().name(), "Dragon");

    ASSERT_EQ(window(*players[0], false), Response::RespOk);
    EXPECT_FALSE(players[1]->tradingWindows.last());
    EXPECT_EQ(update("Bear"), Response::RespContextError);
}

TEST_F(PrereleaseEventTest, ACodeStillInUseCantBeResumed)
{
    createLobby(false, 0, 0, 0, "LIVE12"); // that event is still open
    CommandContainer cont;
    cont.set_room_id(1);
    Command_CreateGame cmd;
    cmd.set_prerelease_event(true);
    cmd.set_event_resume_code("LIVE12");
    cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
    EXPECT_EQ(send(*players[0], cont), Response::RespContextError);
}

TEST_F(PrereleaseEventTest, LeavingTheLobbyDropsAPlayerFromLaterRounds)
{
    const int lobby = fullLobby();
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    for (const auto &table : players[0]->pairings.last().tables()) {
        if (!table.player_b().empty()) {
            ASSERT_TRUE(event->reportResult(
                {QString::fromStdString(table.player_a()), QString::fromStdString(table.player_b()), 2, 0, 0}));
        }
    }
    Server_Game *game = room->getGames().value(lobby);
    ASSERT_NE(game, nullptr);
    for (auto *participant : game->getParticipants()) {
        if (participant->getUserInfo()->name() == "p5") {
            game->removeParticipant(participant, Event_Leave::USER_LEFT);
            break;
        }
    }
    ASSERT_EQ(nextRound(*players[0], lobby), Response::RespOk);
    for (const auto &table : players[0]->pairings.last().tables()) {
        EXPECT_NE(table.player_a(), "p5");
        EXPECT_NE(table.player_b(), "p5");
    }
    bool sawDrop = false;
    for (const auto &line : players[0]->standings.last().standings()) {
        if (line.name() == "p5") {
            sawDrop = line.dropped();
        }
    }
    EXPECT_TRUE(sawDrop);
}

// The lobby's host transfer rewrites hostName under the event's mutex, so every host command must check the host
// under that mutex too: an unlocked read could race a QString assignment (use-after-free of its buffer).

TEST_F(PrereleaseEventTest, PairingChecksTheHostUnderTheLock)
{
    const int lobby = createLobby();
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk); // a round could be paired if the host check passed
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    expectHostCheckUnderTheLock(event, [&] { return event->startNextRound(QStringLiteral("outsider")); });
}

TEST_F(PrereleaseEventTest, RecordingAResultChecksTheHostUnderTheLock)
{
    const int lobby = createLobby();
    ASSERT_EQ(join(*players[1], lobby), Response::RespOk);
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    ASSERT_EQ(event->startNextRound(QStringLiteral("host")), Response::RespOk);
    int table = 0;
    for (const auto &tableInfo : players[1]->pairings.last().tables()) {
        if (!tableInfo.player_b().empty()) {
            table = static_cast<int>(tableInfo.table());
            break;
        }
    }
    ASSERT_GT(table, 0); // a valid round and table: only the host check may refuse the outsider
    expectHostCheckUnderTheLock(event,
                                [&] { return event->setResult(QStringLiteral("outsider"), 1, table, 0, 2, 0, false); });
}

TEST_F(PrereleaseEventTest, TradingWindowChecksTheHostUnderTheLock)
{
    const int lobby = createLobby();
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(lobby);
    ASSERT_TRUE(event);
    expectHostCheckUnderTheLock(event, [&] { return event->setTradingWindow(QStringLiteral("outsider"), true); });
}

} // namespace
