/** @file server_prerelease_results_test.cpp
 *  @brief Prerelease match results: best of 3, agreed draws, host correction (cockatrice-commander#721).
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_deck_validation_strategy.h"
#include "game/server_game.h"
#include "libcockatrice/protocol/pb/event_prerelease.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "movecard_tests/keep_hands_test_helper.h"
#include "server.h"
#include "server_prerelease_event.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QCoreApplication>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_match_draw.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>
#include <vector>

namespace
{
class FirstRng : public RNG_Abstract
{
    unsigned int rand(int min, int) override
    {
        return min;
    }
} firstRng;
} // namespace

RNG_Abstract *rng = &firstRng; // referenced by the server_remote library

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

class ResultHandler : public Server_ProtocolHandler
{
public:
    ResultHandler(Server *_server, Server_DatabaseInterface *_db) : Server_ProtocolHandler(_server, _db)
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
    QList<Event_MatchScore> scores;
    QList<Event_DrawOffer> offers;
    QList<Event_PrereleaseStandings> standings;
    int d20Rolls = 0;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponseCode = item.response().response_code();
        } else if (item.message_type() == ServerMessage::GAME_EVENT_CONTAINER) {
            for (const GameEvent &event : item.game_event_container().event_list()) {
                if (event.HasExtension(Event_MatchScore::ext)) {
                    scores.append(event.GetExtension(Event_MatchScore::ext));
                }
                if (event.HasExtension(Event_DrawOffer::ext)) {
                    offers.append(event.GetExtension(Event_DrawOffer::ext));
                }
                if (event.HasExtension(Event_PrereleaseStandings::ext)) {
                    standings.append(event.GetExtension(Event_PrereleaseStandings::ext));
                }
                if (event.HasExtension(Event_RollDie::ext) && event.GetExtension(Event_RollDie::ext).sides() == 20) {
                    ++d20Rolls;
                }
            }
        }
    }
};

/** A two-player event: one table, so the match game and its players are known. */
class PrereleaseResultsTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    int nextCmdId = 1;
    std::unique_ptr<ResultHandler> host, guest;
    int lobby = -1;
    int match = -1;
    QSharedPointer<Server_PrereleaseEvent> event;
    QString playerA, playerB; // the table's seats

    void SetUp() override
    {
        int id = 1;
        for (const char *name : {"host", "guest"}) {
            ServerInfo_User user;
            user.set_name(name);
            user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
            user.set_id(id++);
            db.addUser(user);
        }
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
        host = std::make_unique<ResultHandler>(&server, &db);
        guest = std::make_unique<ResultHandler>(&server, &db);
        login(*host, "host");
        login(*guest, "guest");

        CommandContainer create;
        create.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description("prerelease");
        cmd.set_prerelease_event(true);
        create.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        ASSERT_EQ(send(*host, create), Response::RespOk);
        lobby = room->getGames().lastKey();

        CommandContainer join;
        join.set_room_id(1);
        Command_JoinGame joinCmd;
        joinCmd.set_game_id(lobby);
        join.add_room_command()->MutableExtension(Command_JoinGame::ext)->CopyFrom(joinCmd);
        ASSERT_EQ(send(*guest, join), Response::RespOk);

        event = room->getPrereleaseEvent(lobby);
        ASSERT_TRUE(event);
        ASSERT_EQ(event->startNextRound("host"), Response::RespOk);
        match = event->matchGameId(1, 1);
        ASSERT_GE(match, 0);
        const auto &standing = event->standings();
        ASSERT_EQ(standing.size(), 2);
        auto *strategy = matchStrategy();
        ASSERT_NE(strategy, nullptr);
        playerA = strategy->result().first;
        playerB = strategy->result().second;
    }

    void TearDown() override
    {
        event.reset();
        delete room;
        room = nullptr;
    }

    Response::ResponseCode send(ResultHandler &h, CommandContainer &cont)
    {
        cont.set_cmd_id(nextCmdId++);
        h.processCommandContainer(cont);
        return h.lastResponseCode;
    }

    void login(ResultHandler &h, const char *name)
    {
        CommandContainer cont;
        Command_Login cmd;
        cmd.set_user_name(name);
        cont.add_session_command()->MutableExtension(Command_Login::ext)->CopyFrom(cmd);
        ASSERT_EQ(send(h, cont), Response::RespOk);
        CommandContainer joinRoom;
        Command_JoinRoom jr;
        jr.set_room_id(1);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->CopyFrom(jr);
        ASSERT_EQ(send(h, joinRoom), Response::RespOk);
    }

    Server_Game *matchGame() const
    {
        return room->getGames().value(match);
    }

    Server_PrereleaseMatchResult *matchStrategy() const
    {
        Server_Game *game = matchGame();
        return game ? dynamic_cast<Server_PrereleaseMatchResult *>(game->getMatchResultStrategy()) : nullptr;
    }

    Server_AbstractPlayer *seat(const QString &name) const
    {
        for (auto *player : matchGame()->getPlayers()) {
            if (QString::fromStdString(player->getUserInfo()->name()) == name) {
                return player;
            }
        }
        return nullptr;
    }

    Response::ResponseCode command(const QString &who, const GameCommand &cmd)
    {
        ResponseContainer rc(1);
        GameEventStorage ges;
        const Response::ResponseCode code = seat(who)->processGameCommand(cmd, rc, ges);
        ges.sendToGame(matchGame());
        return code;
    }

    void startGame()
    {
        Server_Game *game = matchGame();
        ASSERT_NE(game, nullptr);
        // Results, not deck legality, are under test here (server_prerelease_deck_test covers the pool check).
        game->setDeckValidationStrategy(new Server_DefaultDeckValidationStrategy);
        for (auto *participant : game->getPlayers()) {
            GameCommand deck;
            deck.MutableExtension(Command_DeckSelect::ext)->set_deck(DeckList().writeToString_Native().toStdString());
            ResponseContainer rc(1);
            GameEventStorage ges;
            ASSERT_EQ(participant->processGameCommand(deck, rc, ges), Response::RespOk);
            participant->setReadyStart(true);
        }
        game->startGameIfReady(false);
        QCoreApplication::processEvents();
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /** Plays one game to the end: @p loser concedes. */
    void playGame(const QString &loser)
    {
        startGame();
        GameCommand concede;
        concede.MutableExtension(Command_Concede::ext);
        ASSERT_EQ(command(loser, concede), Response::RespOk);
        QCoreApplication::processEvents(); // the queued result, then the closed game's deleteLater
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    int pointsOf(const QString &name) const
    {
        for (const auto &s : event->standings()) {
            if (s.name == name) {
                return s.matchPoints;
            }
        }
        return -1;
    }
};

TEST_F(PrereleaseResultsTest, EachGameStartsWithARollForTheFirstTurn)
{
    // webatrice#291: prerelease matches play without commander rules, but still roll a d20 for who goes first.
    ASSERT_FALSE(matchGame()->getCommanderRules());
    const int before = host->d20Rolls;
    startGame();
    EXPECT_GE(host->d20Rolls - before, 2) << "both players roll at least once";
}

TEST_F(PrereleaseResultsTest, TwoNilEndsTheMatchClosesTheGameAndScoresTheWinner)
{
    playGame(playerB);
    ASSERT_NE(matchGame(), nullptr) << "one game doesn't decide a match";
    EXPECT_EQ(event->standings().first().matchesPlayed, 0);
    playGame(playerB);
    EXPECT_EQ(matchGame(), nullptr) << "a decided match closes its game";
    EXPECT_EQ(pointsOf(playerA), swiss::kWinPoints);
    EXPECT_EQ(pointsOf(playerB), 0);
    ASSERT_GE(host->scores.size(), 2);
    const Event_MatchScore &last = host->scores.last();
    EXPECT_TRUE(last.decided());
    EXPECT_EQ(last.games_played(), 2u);
    EXPECT_FALSE(host->standings.isEmpty()); // the round's last result sends the standings
    EXPECT_TRUE(host->standings.last().finished() == false);
    EXPECT_EQ(event->startNextRound("host"), Response::RespOk); // the round is complete
}

TEST_F(PrereleaseResultsTest, TwoOneGoesToAThirdGame)
{
    playGame(playerB);
    playGame(playerA);
    ASSERT_NE(matchGame(), nullptr);
    playGame(playerA);
    EXPECT_EQ(matchGame(), nullptr);
    EXPECT_EQ(pointsOf(playerB), swiss::kWinPoints);
    for (const auto &s : event->standings()) {
        EXPECT_EQ(s.gamesPlayed, 3);
    }
}

TEST_F(PrereleaseResultsTest, OneAllWithADrawnThirdGameIsAMatchDraw)
{
    playGame(playerB);
    playGame(playerA);
    startGame();
    // Nobody left standing (both lose at once): a drawn game.
    Server_Game *game = matchGame();
    QMutexLocker locker(&game->gameMutex);
    EXPECT_TRUE(matchStrategy()->onGameFinished(game, 0, nullptr));
    locker.unlock();
    QCoreApplication::processEvents();
    EXPECT_EQ(pointsOf(playerA), swiss::kDrawPoints);
    EXPECT_EQ(pointsOf(playerB), swiss::kDrawPoints);
}

TEST_F(PrereleaseResultsTest, AnAgreedDrawEndsTheMatchAsADrawWhateverTheScore)
{
    playGame(playerB); // A leads 1-0
    GameCommand offer;
    offer.MutableExtension(Command_OfferDraw::ext);
    GameCommand accept;
    accept.MutableExtension(Command_AcceptDraw::ext);
    EXPECT_EQ(command(playerB, accept), Response::RespContextError); // nothing to accept yet
    ASSERT_EQ(command(playerA, offer), Response::RespOk);
    EXPECT_EQ(command(playerA, accept), Response::RespContextError); // not your own offer
    ASSERT_FALSE(guest->offers.isEmpty());
    ASSERT_EQ(command(playerB, accept), Response::RespOk);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(matchGame(), nullptr);
    EXPECT_EQ(pointsOf(playerA), swiss::kDrawPoints);
    EXPECT_EQ(pointsOf(playerB), swiss::kDrawPoints);
    ASSERT_FALSE(host->scores.isEmpty());
    EXPECT_TRUE(host->scores.last().agreed_draw());
}

// #4683: there is no draw to agree before the first game starts.
TEST_F(PrereleaseResultsTest, NoDrawIsOfferedBeforeTheFirstGame)
{
    GameCommand offer;
    offer.MutableExtension(Command_OfferDraw::ext);
    EXPECT_EQ(command(playerA, offer), Response::RespGameNotStarted);
}

TEST_F(PrereleaseResultsTest, TheNextGameActionWithdrawsADrawOffer)
{
    startGame();
    GameCommand offer;
    offer.MutableExtension(Command_OfferDraw::ext);
    ASSERT_EQ(command(playerA, offer), Response::RespOk);
    GameCommand concede; // any game action
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(command(playerB, concede), Response::RespOk);
    QCoreApplication::processEvents();
    ASSERT_GE(host->offers.size(), 2);
    EXPECT_EQ(host->offers.last().player_id(), -1);
    GameCommand accept;
    accept.MutableExtension(Command_AcceptDraw::ext);
    EXPECT_EQ(command(playerB, accept), Response::RespContextError);
}

TEST_F(PrereleaseResultsTest, LeavingBetweenGamesCountsNoGame)
{
    Server_Game *game = matchGame();
    {
        QMutexLocker locker(&game->gameMutex);
        game->removeParticipant(seat(playerB), Event_Leave::USER_LEFT);
    }
    QCoreApplication::processEvents();
    EXPECT_NE(matchGame(), nullptr);
    EXPECT_EQ(matchStrategy()->result().firstWins + matchStrategy()->result().secondWins, 0);
}

TEST_F(PrereleaseResultsTest, TheHostSetsAndCorrectsAResult)
{
    EXPECT_EQ(event->setResult("guest", 1, 1, 2, 0, 0, false), Response::RespFunctionNotAllowed);
    EXPECT_EQ(event->setResult("host", 2, 1, 2, 0, 0, false), Response::RespContextError); // not this round
    EXPECT_EQ(event->setResult("host", 1, 2, 2, 0, 0, false), Response::RespContextError); // no such table
    EXPECT_EQ(event->setResult("host", 1, 1, 3, 0, 0, false), Response::RespContextError); // not a best-of-3 score
    ASSERT_EQ(event->setResult("host", 1, 1, 2, 0, 0, false), Response::RespOk);
    EXPECT_EQ(pointsOf(playerA), swiss::kWinPoints);
    ASSERT_EQ(event->setResult("host", 1, 1, 1, 2, 0, false), Response::RespOk); // correction
    EXPECT_EQ(pointsOf(playerA), 0);
    EXPECT_EQ(pointsOf(playerB), swiss::kWinPoints);
    EXPECT_EQ(event->standings().first().name, playerB);

    // Through the room command too.
    CommandContainer cont;
    cont.set_room_id(1);
    Command_PrereleaseSetResult cmd;
    cmd.set_event_id(lobby);
    cmd.set_round(1);
    cmd.set_table(1);
    cmd.set_wins_a(1);
    cmd.set_wins_b(1);
    cmd.set_agreed_draw(true);
    cont.add_room_command()->MutableExtension(Command_PrereleaseSetResult::ext)->CopyFrom(cmd);
    ASSERT_EQ(send(*host, cont), Response::RespOk);
    EXPECT_EQ(pointsOf(playerA), swiss::kDrawPoints);
    EXPECT_EQ(send(*guest, cont), Response::RespFunctionNotAllowed);
}

/** A sealed Commander event: one pod of four, one game, the last player standing wins. */
class CommanderPodResultsTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    int nextCmdId = 1;
    std::vector<std::unique_ptr<ResultHandler>> handlers; // handlers[0] is the host
    int lobby = -1;
    int match = -1;
    QSharedPointer<Server_PrereleaseEvent> event;
    QStringList pod;

    void SetUp() override
    {
        const QStringList names{"host", "p2", "p3", "p4"};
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
        for (const QString &name : names) {
            handlers.push_back(std::make_unique<ResultHandler>(&server, &db));
            login(*handlers.back(), name);
        }

        CommandContainer create;
        create.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description("sealed commander");
        cmd.set_prerelease_event(true);
        cmd.set_sealed_commander(true);
        create.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        ASSERT_EQ(send(*handlers[0], create), Response::RespOk);
        lobby = room->getGames().lastKey();
        for (size_t i = 1; i < handlers.size(); ++i) {
            CommandContainer join;
            join.set_room_id(1);
            Command_JoinGame joinCmd;
            joinCmd.set_game_id(lobby);
            join.add_room_command()->MutableExtension(Command_JoinGame::ext)->CopyFrom(joinCmd);
            ASSERT_EQ(send(*handlers[i], join), Response::RespOk);
        }

        event = room->getPrereleaseEvent(lobby);
        ASSERT_TRUE(event);
        ASSERT_EQ(event->startNextRound("host"), Response::RespOk);
        match = event->matchGameId(1, 1);
        ASSERT_GE(match, 0);
        for (auto *player : matchGame()->getPlayers()) {
            pod << QString::fromStdString(player->getUserInfo()->name());
        }
        std::sort(pod.begin(), pod.end());
        ASSERT_EQ(pod.size(), 4);
    }

    void TearDown() override
    {
        event.reset();
        delete room;
        room = nullptr;
    }

    Response::ResponseCode send(ResultHandler &h, CommandContainer &cont)
    {
        cont.set_cmd_id(nextCmdId++);
        h.processCommandContainer(cont);
        return h.lastResponseCode;
    }

    void login(ResultHandler &h, const QString &name)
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

    Server_Game *matchGame() const
    {
        return room->getGames().value(match);
    }

    Server_AbstractPlayer *seat(const QString &name) const
    {
        for (auto *player : matchGame()->getPlayers()) {
            if (QString::fromStdString(player->getUserInfo()->name()) == name) {
                return player;
            }
        }
        return nullptr;
    }

    void startGame()
    {
        Server_Game *game = matchGame();
        ASSERT_NE(game, nullptr);
        game->setDeckValidationStrategy(new Server_DefaultDeckValidationStrategy);
        for (auto *participant : game->getPlayers()) {
            GameCommand deck;
            deck.MutableExtension(Command_DeckSelect::ext)->set_deck(DeckList().writeToString_Native().toStdString());
            ResponseContainer rc(1);
            GameEventStorage ges;
            ASSERT_EQ(participant->processGameCommand(deck, rc, ges), Response::RespOk);
            participant->setReadyStart(true);
        }
        game->startGameIfReady(false);
        QCoreApplication::processEvents();
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    void concede(const QString &name)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_Concede::ext);
        ResponseContainer rc(1);
        GameEventStorage ges;
        ASSERT_EQ(seat(name)->processGameCommand(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(matchGame());
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    Response::ResponseCode command(const QString &who, const GameCommand &cmd)
    {
        ResponseContainer rc(1);
        GameEventStorage ges;
        const Response::ResponseCode code = seat(who)->processGameCommand(cmd, rc, ges);
        if (matchGame()) {
            ges.sendToGame(matchGame());
        }
        return code;
    }

    int pointsOf(const QString &name) const
    {
        for (const auto &s : event->standings()) {
            if (s.name == name) {
                return s.matchPoints;
            }
        }
        return -1;
    }
};

TEST_F(CommanderPodResultsTest, TheLastPlayerStandingWinsThePodAndTheEventScoresIt)
{
    ASSERT_TRUE(matchGame()->getCommanderRules());
    EXPECT_EQ(matchGame()->getStartingLifeTotal(), 40);
    startGame();
    const QString winner = pod.first();
    for (const QString &name : pod) {
        if (name != winner) {
            concede(name);
        }
    }
    EXPECT_EQ(matchGame(), nullptr) << "the pod's one game closes its table";
    EXPECT_EQ(pointsOf(winner), swiss::kWinPoints);
    for (const QString &name : pod) {
        if (name != winner) {
            EXPECT_EQ(pointsOf(name), 0);
        }
    }
    // The host corrects the reported winner.
    const QString other = pod.at(1);
    EXPECT_EQ(event->setResult("host", 1, 1, 0, 0, 0, false, {other}), Response::RespOk);
    EXPECT_EQ(pointsOf(other), swiss::kWinPoints);
    EXPECT_EQ(pointsOf(winner), 0);
    EXPECT_EQ(event->startNextRound("host"), Response::RespOk); // the round is complete
}

TEST_F(CommanderPodResultsTest, APodDrawNeedsEveryRemainingPlayer)
{
    startGame();
    GameCommand offer;
    offer.MutableExtension(Command_OfferDraw::ext);
    GameCommand accept;
    accept.MutableExtension(Command_AcceptDraw::ext);
    ASSERT_EQ(command(pod.at(0), offer), Response::RespOk);
    EXPECT_EQ(command(pod.at(0), accept), Response::RespContextError); // your own offer
    ASSERT_EQ(command(pod.at(1), accept), Response::RespOk);
    EXPECT_EQ(command(pod.at(1), accept), Response::RespContextError); // accepted once
    ASSERT_NE(matchGame(), nullptr) << "two of four accepted: still playing";
    ASSERT_EQ(command(pod.at(2), accept), Response::RespOk);
    ASSERT_NE(matchGame(), nullptr) << "three of four accepted: still playing";
    ASSERT_EQ(command(pod.at(3), accept), Response::RespOk);
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(matchGame(), nullptr);
    for (const QString &name : pod) {
        EXPECT_EQ(pointsOf(name), swiss::kDrawPoints);
    }
}

// #4683: only a player still in the game offers or accepts a draw, and an offer dies with its player.
TEST_F(CommanderPodResultsTest, ADrawVoteNeedsPlayersStillInTheGame)
{
    startGame();
    GameCommand offer;
    offer.MutableExtension(Command_OfferDraw::ext);
    GameCommand accept;
    accept.MutableExtension(Command_AcceptDraw::ext);
    concede(pod.at(0));
    EXPECT_EQ(command(pod.at(0), offer), Response::RespContextError);
    ASSERT_EQ(command(pod.at(1), offer), Response::RespOk);
    EXPECT_EQ(command(pod.at(0), accept), Response::RespContextError);
}

TEST_F(CommanderPodResultsTest, APodGameWithNobodyStandingIsADraw)
{
    startGame();
    Server_Game *game = matchGame();
    auto *podResult = dynamic_cast<Server_CommanderPodMatchResult *>(game->getMatchResultStrategy());
    ASSERT_NE(podResult, nullptr);
    {
        QMutexLocker locker(&game->gameMutex);
        EXPECT_TRUE(podResult->onGameFinished(game, 0, nullptr));
    }
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for (const QString &name : pod) {
        EXPECT_EQ(pointsOf(name), swiss::kDrawPoints);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
