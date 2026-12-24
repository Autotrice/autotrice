/** @file server_prerelease_event.h
 *  @brief A prerelease event run from a lobby game: Swiss rounds, one match game per table (cockatrice-commander#720).
 *  @ingroup Server
 */
#ifndef SERVER_PRERELEASE_EVENT_H
#define SERVER_PRERELEASE_EVENT_H

#include "game/game_config.h"
#include "game/server_game_lifecycle_strategy.h"
#include "game/server_match_game_factory.h"
#include "game/server_match_result_strategy.h"
#include "server_swiss.h"
#include "server_swiss_pods.h"

#include <QDateTime>
#include <QList>
#include <QMutex>
#include <QSharedPointer>
#include <QString>
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>

class Server_Room;
namespace google::protobuf
{
class Message;
}

/** The event lobby never starts as a game: players wait in it between rounds. */
class Server_PrereleaseLobbyLifecycle : public Server_GameLifecycleStrategy
{
public:
    StartAction onGameStarting(Server_Game *) override
    {
        return StartAction::Handled;
    }
};

/**
 * One prerelease event, owned by its room and keyed by the lobby game's id. The host pairs each round with
 * Command_PrereleaseNextRound: round 1 registers everyone seated in the lobby, later rounds drop players who left it.
 * Every non-bye table becomes a match game that only its paired players may sit in. Pairings and standings go to the
 * lobby as game events.
 *
 * A normal event plays 1v1 best-of-3 matches at 20 life. A sealed Commander event instead builds Commander decks and
 * plays one 40-life Commander game per pod of up to four (commander rules on).
 */
class Server_PrereleaseEvent : public Server_MatchGameFactory, public QEnableSharedFromThis<Server_PrereleaseEvent>
{
public:
    /// A lobby holds at most this many players.
    static constexpr int kMaxPlayers = 128;

    Server_PrereleaseEvent(Server_Room *room,
                           int lobbyGameId,
                           const QString &hostName,
                           bool commanderSealed = false,
                           int rounds = 3,
                           int podSize = 4,
                           int roundMinutes = 50,
                           const QString &code = {},
                           const CommanderLimitedConfig &commanderLimited = {});

    bool isCommanderSealed() const
    {
        return commanderSealed;
    }
    const QString &getCode() const
    {
        return code;
    }

    int getLobbyGameId() const
    {
        return lobbyGameId;
    }
    const QString &getHostName() const
    {
        return hostName;
    }
    /// Follows the lobby game's host when it changes hands (the previous host left).
    void setHostName(const QString &name)
    {
        QMutexLocker locker(&mutex);
        hostName = name;
    }
    Server_Room *getRoom() const
    {
        return room;
    }

    /** Pairs the next round for @p requester (must be the host) and creates its match games. Takes no lock the
     *  caller may hold except Server::roomsLock (read). */
    Response::ResponseCode startNextRound(const QString &requester);

    /** Records a finished match of the current round; sends the standings once the round's last result is in. */
    bool reportResult(const swiss::MatchResult &result);
    /** Replaces a recorded result of the current round and sends the standings again. */
    bool correctResult(const swiss::MatchResult &result);
    /** Records a finished Commander pod of the current round (sealed Commander events). */
    bool reportPodResult(const swiss::PodResult &result);
    /** Replaces a recorded pod result of the current round. */
    bool correctPodResult(const swiss::PodResult &result);
    /** Host command: records or corrects @p table (1-based) of the current @p round and sends the standings. */
    Response::ResponseCode setResult(const QString &requester,
                                     int round,
                                     int table,
                                     int winsA,
                                     int winsB,
                                     int draws,
                                     bool agreedDraw,
                                     const QStringList &winners = {});
    /** Host command: opens or closes the trading window, when players may replace their pools. */
    Response::ResponseCode setTradingWindow(const QString &requester, bool open);

    /** The match game of @p table (1-based) in @p round, or -1. */
    int matchGameId(int round, int table) const;
    int roundNumber() const;
    /** The pairings and standings last sent to the lobby, for a player who joins or reconnects after the event
     *  started; false before round 1. Takes only a leaf lock, so it's safe under the lobby's game mutex. */
    bool lastSent(Event_PrereleasePairings &pairings, Event_PrereleaseStandings &standings) const;
    bool finished() const;
    QList<swiss::Standing> standings() const;
    /** Test hook: a deterministic shuffle. */
    void setRandom(swiss::RandBelow randBelow);

    /** Restores a resumed event's rounds, results and clock from its saved state, and sends them to the lobby. */
    void restoreEngine(const QJsonObject &state);

    /** The round clock ran out (or a test fires it): records a draw for the round's open tables and closes their
     *  games. Late, or for an already finished round: nothing. */
    void onRoundTimeUp(int round);

    // Server_MatchGameFactory
    Server_Game *createMatchGame(const GameConfig &config, int &outGameId) override;
    Server_AbstractUserInterface *getUserInterface(const QString &playerName) override;
    void addGameToRoom(Server_Game *game) override;

private:
    Server_Room *room;
    const int lobbyGameId;
    QString hostName; ///< guarded by @c mutex
    const QString code;
    const bool commanderSealed;
    const int roundMinutes;
    const CommanderLimitedConfig commanderLimited;
    QDateTime roundStartedAt;       ///< when the current round was paired (invalid before round 1)
    bool tradingWindowOpen = false; ///< players may replace their pools (host opened the window)
    swiss::Event event;
    swiss::PodEvent podEvent;
    swiss::RandBelow randBelow;
    QList<QList<int>> roundGameIds; ///< per round, the match game id of each table (-1 for a bye)
    mutable QMutex mutex;
    mutable QMutex sentMutex; ///< guards the three below only; never held while taking another lock
    mutable Event_PrereleasePairings sentPairings;
    mutable Event_PrereleaseStandings sentStandings;
    mutable bool hasSent = false;

    /** The lobby's seated players and its config template; false when the lobby is gone. */
    bool readLobby(QStringList &players, GameConfig &matchConfig, bool &draftEvent) const;
    void sendToLobby(const ::google::protobuf::Message &gameEvent) const;
    void sendPairings() const;
    void sendStandings() const;
    /** Writes the event's settings, pools and engine state to the store. Call under @c mutex. */
    void persist() const;
    /** Fires onRoundTimeUp(@p round) after @p seconds. */
    void scheduleRoundTimer(int round, int seconds);
    /** Closes the match game @p gameId, if it is still open. */
    void closeMatchGame(int gameId);
};

/**
 * The result keeper of one prerelease match game (cockatrice-commander#721): counts game wins, and the match is over
 * at 2 wins, after 3 games (the leader wins, level is a draw), or on an agreed draw. The result goes to the event
 * through a queued call on the room, since a game ends inside a game command with the room's game locks held.
 */
class Server_PrereleaseMatchResult : public Server_MatchResultStrategy
{
public:
    static constexpr int kWinsNeeded = 2;
    static constexpr int kMaxGames = 3;

    Server_PrereleaseMatchResult(QWeakPointer<Server_PrereleaseEvent> event,
                                 const QString &playerA,
                                 const QString &playerB);

    bool onGameFinished(Server_Game *game, int playing, Server_AbstractPlayer *lastPlayer) override;
    /** Ends the match as an agreed draw (game mutex held). */
    void agreeDraw(Server_Game *game);
    bool isDecided() const
    {
        return decided;
    }
    swiss::MatchResult result() const
    {
        return {playerA, playerB, winsA, winsB, draws, agreed};
    }

private:
    QWeakPointer<Server_PrereleaseEvent> event;
    const QString playerA;
    const QString playerB;
    int winsA = 0;
    int winsB = 0;
    int draws = 0;
    bool decided = false;
    bool agreed = false;

    void sendScore(Server_Game *game) const;
    void deliver() const;
};

/**
 * The result keeper of one Commander pod game in a sealed Commander event: a single game, so the last player
 * standing (or a draw when nobody is) ends the pod and goes to the event through a queued call on the room.
 */
class Server_CommanderPodMatchResult : public Server_MatchResultStrategy
{
public:
    Server_CommanderPodMatchResult(QWeakPointer<Server_PrereleaseEvent> event, const QStringList &players);

    bool onGameFinished(Server_Game *game, int playing, Server_AbstractPlayer *lastPlayer) override;
    /** Ends the pod as an agreed draw, all remaining players having accepted (game mutex held). */
    void agreeDraw(Server_Game *game);
    bool isDecided() const
    {
        return decided;
    }

private:
    QWeakPointer<Server_PrereleaseEvent> event;
    const QStringList players;
    bool decided = false;

    void deliver(const swiss::PodResult &result) const;
};

#endif
