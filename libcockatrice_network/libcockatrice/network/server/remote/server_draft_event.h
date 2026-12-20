/** @file server_draft_event.h
 *  @brief The draft run in a draft game lobby: pods, packs, picks and drafted pools.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_EVENT_H
#define SERVER_DRAFT_EVENT_H

#include "server_draft.h"

#include <QMutex>
#include <QString>
#include <libcockatrice/protocol/pb/response_draft.pb.h>
#include <memory>
#include <vector>

class Server_Game;
class Server_Room;

/**
 * One draft event, owned by its room and keyed by the lobby game's id. The host starts it with a set; every
 * seated player's client collates its packs from that set (as it does for a prerelease kit) and submits them.
 * The server deals the packs, takes one card per pick and passes the rest.
 *
 * The seated players are split into pods of up to Server_Draft::kMaxSeats, each drafting on its own; a lobby of
 * eight or fewer is a single pod. The packs go to each player as private Event_DraftState events;
 * Event_DraftStarted and the pool are public. Once every pod has picked every card the drafted pools are
 * submitted to Server_PrereleasePools, so the existing pool commands and deck check apply: a Draft Commander
 * lobby then starts one Commander pod, a regular draft event pairs Swiss rounds.
 */
class Server_DraftEvent
{
public:
    Server_DraftEvent(Server_Room *room, int gameId, const QString &hostName);

    int getGameId() const
    {
        return gameId;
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

    /** Host only: seats everyone in the lobby and starts the draft. A set, or a custom cube. */
    Response_Draft::Status start(const QString &requester,
                                 const QString &setCode,
                                 int packs,
                                 int pickSeconds,
                                 const QList<PrereleasePoolCard> &cube,
                                 int packSize,
                                 Response_Draft &re);
    /** A seated player submits every pack it opened, once. */
    Response_Draft::Status
    submitPacks(const QString &requester, const QList<QList<PrereleasePoolCard>> &packs, Response_Draft &re);
    /** Takes card @p cardIndex of @p player's pack (the host may pick for another player, an absent one). */
    Response_Draft::Status pick(const QString &requester, const QString &player, int cardIndex, Response_Draft &re);
    /** A seat's player left the lobby: resolve their pending picks so the draft can't stall. */
    void playerLeft(const QString &name);
    /** The pick clock ran out on @p podIndex's wave: takes a card for every seat that hasn't picked. */
    void expireWave(int podIndex);
    /** Every card of every pack has been picked. */
    bool complete() const;
    /** The caller's view of the draft, for Command_DraftStatus. */
    void status(const QString &requester, Response_Draft &re);

    /** Splits @p seats into balanced pods of at most Server_Draft::kMaxSeats, keeping seat order. */
    static QList<QStringList> splitIntoPods(const QStringList &seats);

private:
    /// One draft pod and the start of its current pick wave, for the clock.
    struct Pod
    {
        std::unique_ptr<Server_Draft> draft;
        qint64 waveStartedMs = 0;
    };

    /** The lobby's seated players in seat order, and its game; empty when the lobby is gone. */
    QStringList seatedPlayers() const;
    int playerIdOf(const QString &name) const;
    /** The pod @p player drafts in, or -1. */
    int podOf(const QString &player) const;
    bool allComplete() const;
    void sendPublic(const ::google::protobuf::Message &event) const;
    void sendState(const QString &player) const;
    void sendPodStates(int podIndex) const;
    void sendAllStates() const;
    /** Picks for seats whose player left the lobby, so a disconnect can't stall the draft. */
    void pickAbsentSeats();
    /** After a pick wave changed: stores a finished draft's pools and pushes the new states. */
    void afterChange(int podIndex, int beforeRound, int beforePick, const QString &player);
    /** Arms the pick clock for @p podIndex's current wave; stale timers find a newer wave and do nothing. */
    void scheduleTimeout(int podIndex);
    void clockExpired(int podIndex);
    void expireWaveLocked(int podIndex);
    void storePools();
    void fill(const QString &player, Response_Draft &re) const;
    /** Seconds left in @p podIndex's current pick; the clock is shown, not enforced. */
    int secondsLeft(int podIndex) const;

    Server_Room *room;
    const int gameId;
    QString hostName; ///< guarded by @c mutex
    mutable QMutex mutex;
    std::vector<Pod> pods;
    QString setCode;
    QList<PrereleasePoolCard> cube;
    int packCount = 3;
    int packSize = 15;
    int pickSeconds = 90;
    bool started = false;
};

#endif
