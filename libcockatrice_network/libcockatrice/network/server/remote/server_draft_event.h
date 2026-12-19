/** @file server_draft_event.h
 *  @brief The draft run in a Draft Commander game lobby: packs, picks and drafted pools.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_EVENT_H
#define SERVER_DRAFT_EVENT_H

#include "server_draft.h"

#include <QMutex>
#include <QString>
#include <libcockatrice/protocol/pb/response_draft.pb.h>

class Server_Game;
class Server_Room;

/**
 * One Draft Commander draft, owned by its room and keyed by the lobby game's id. The host starts it with a set;
 * every seated player's client collates its packs from that set (as it does for a prerelease kit) and submits
 * them. The server deals the packs, takes one card per pick and passes the rest (Server_Draft).
 *
 * The packs go to each player as private Event_DraftState events; Event_DraftStarted and the pool are public.
 * Once every card is picked the drafted pools are submitted to Server_PrereleasePools, so the existing pool
 * commands and deck check apply, and the lobby game may start as one Commander pod.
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

    /** Host only: seats everyone in the lobby and starts the draft for @p setCode with @p packs per player. */
    Response_Draft::Status start(const QString &requester, const QString &setCode, int packs, Response_Draft &re);
    /** A seated player submits every pack it opened, once. */
    Response_Draft::Status
    submitPacks(const QString &requester, const QList<QList<PrereleasePoolCard>> &packs, Response_Draft &re);
    /** Takes card @p cardIndex of @p player's pack (the host may pick for another player, an absent one). */
    Response_Draft::Status pick(const QString &requester, const QString &player, int cardIndex, Response_Draft &re);
    /** The caller's view of the draft, for Command_DraftStatus. */
    void status(const QString &requester, Response_Draft &re) const;

private:
    /** The lobby's seated players in seat order, and its game; empty when the lobby is gone. */
    QStringList seatedPlayers() const;
    int playerIdOf(const QString &name) const;
    void sendPublic(const ::google::protobuf::Message &event) const;
    void sendState(const QString &player) const;
    void sendAllStates() const;
    /** Picks for seats whose player left the lobby, so a disconnect can't stall the draft. */
    void pickAbsentSeats();
    void storePools();
    void fill(const QString &player, Response_Draft &re) const;

    Server_Room *room;
    const int gameId;
    const QString hostName;
    mutable QMutex mutex;
    std::unique_ptr<Server_Draft> draft;
    QString setCode;
    int packCount = 3;
    bool started = false;
};

#endif
