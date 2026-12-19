#include "server_draft_event.h"

#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "server.h"
#include "server_prerelease_pools.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QReadLocker>
#include <libcockatrice/protocol/pb/event_draft.pb.h>

namespace
{
/** The state fields shared by Event_DraftState and Response_Draft, from the draft as it is now. */
template <class T> void fillState(const Server_Draft *draft, const QString &player, int secondsLeft, T &out)
{
    if (!draft) {
        out.set_waiting(true);
        return;
    }
    out.set_pack_round(draft->packRound());
    out.set_pick_number(draft->pickNumber());
    for (const PrereleasePoolCard &card : draft->currentPack(player)) {
        *out.add_pack() = card;
    }
    const bool picked = draft->hasPickedThisWave(player);
    out.set_picked(picked);
    out.set_waiting(!draft->complete() && (!draft->started() || picked));
    out.set_seconds_left(secondsLeft);
    if (draft->complete()) {
        out.set_complete(true);
        for (const PrereleasePoolCard &card : draft->pool(player)) {
            *out.add_pool() = card;
        }
    }
}
} // namespace

Server_DraftEvent::Server_DraftEvent(Server_Room *_room, int _gameId, const QString &_hostName)
    : room(_room), gameId(_gameId), hostName(_hostName)
{
}

QStringList Server_DraftEvent::seatedPlayers() const
{
    QStringList names;
    QReadLocker gamesLocker(&room->gamesLock);
    Server_Game *game = room->getGames().value(gameId);
    if (!game) {
        return names;
    }
    QMutexLocker gameLocker(&game->gameMutex);
    for (Server_AbstractParticipant *participant : game->getParticipants().values()) {
        if (!participant->isSpectator()) {
            names.append(QString::fromStdString(participant->getUserInfo()->name()));
        }
    }
    return names;
}

int Server_DraftEvent::playerIdOf(const QString &name) const
{
    QReadLocker gamesLocker(&room->gamesLock);
    Server_Game *game = room->getGames().value(gameId);
    if (!game) {
        return -1;
    }
    QMutexLocker gameLocker(&game->gameMutex);
    for (auto it = game->getParticipants().constBegin(); it != game->getParticipants().constEnd(); ++it) {
        if (QString::fromStdString(it.value()->getUserInfo()->name()) == name) {
            return it.key();
        }
    }
    return -1;
}

void Server_DraftEvent::sendPublic(const ::google::protobuf::Message &event) const
{
    QReadLocker gamesLocker(&room->gamesLock);
    if (Server_Game *game = room->getGames().value(gameId)) {
        game->sendGameEventContainer(game->prepareGameEvent(event, -1));
    }
}

void Server_DraftEvent::sendState(const QString &player) const
{
    const int playerId = playerIdOf(player);
    if (playerId < 0) {
        return; // left the lobby
    }
    Event_DraftState state;
    fillState(draft.get(), player, secondsLeft(), state);
    QReadLocker gamesLocker(&room->gamesLock);
    if (Server_Game *game = room->getGames().value(gameId)) {
        game->sendGameEventContainer(game->prepareGameEvent(state, playerId), GameEventStorageItem::SendToPrivate,
                                     playerId);
    }
}

void Server_DraftEvent::sendAllStates() const
{
    if (!draft) {
        return;
    }
    for (const QString &name : draft->seats()) {
        sendState(name);
    }
}

void Server_DraftEvent::fill(const QString &player, Response_Draft &re) const
{
    re.set_game_id(gameId);
    if (!draft) {
        re.set_waiting(true);
        return;
    }
    re.set_set_code(setCode.toStdString());
    re.set_packs(packCount);
    for (const QString &name : draft->seats()) {
        re.add_seat(name.toStdString());
    }
    re.set_pick_seconds(pickSeconds);
    fillState(draft.get(), player, secondsLeft(), re);
}

Response_Draft::Status Server_DraftEvent::start(const QString &requester,
                                                const QString &rawSetCode,
                                                int packs,
                                                int rawPickSeconds,
                                                const QList<PrereleasePoolCard> &rawCube,
                                                int rawPackSize,
                                                Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    if (requester != hostName) {
        return Response_Draft::NOT_HOST;
    }
    if (started) {
        return Response_Draft::ALREADY_STARTED;
    }
    const QString wanted = rawSetCode.trimmed().toLower();
    packCount = qBound(1, packs, Server_Draft::kMaxPacks);
    packSize = qBound(1, rawPackSize, Server_Draft::kMaxPackCards);
    pickSeconds = qBound(0, rawPickSeconds, 3600);
    cube.clear();
    for (const PrereleasePoolCard &card : rawCube) {
        if (card.name().empty() || cube.size() >= 2000) {
            return Response_Draft::BAD_PACKS;
        }
        cube.append(card);
    }
    if (cube.isEmpty()) {
        if (wanted.isEmpty() || wanted.size() > 8) {
            return Response_Draft::BAD_SET;
        }
    } else if (cube.size() < packCount * packSize) {
        // Each client makes its own packs from the whole cube, so it needs a full round's worth.
        return Response_Draft::BAD_PACKS;
    }
    const QStringList seats = seatedPlayers();
    if (seats.size() < 2 || seats.size() > Server_Draft::kMaxSeats) {
        return Response_Draft::BAD_PLAYERS;
    }
    setCode = wanted;
    draft = std::make_unique<Server_Draft>(seats, packCount);
    started = true;
    waveStartedMs = QDateTime::currentMSecsSinceEpoch();

    Event_DraftStarted event;
    event.set_set_code(setCode.toStdString());
    event.set_packs(packCount);
    event.set_pack_size(packSize);
    event.set_pick_seconds(pickSeconds);
    for (const PrereleasePoolCard &card : cube) {
        *event.add_cube() = card;
    }
    for (const QString &name : seats) {
        event.add_seat(name.toStdString());
    }
    sendPublic(event);
    for (const QString &name : seats) {
        sendState(name);
    }
    fill(requester, re);
    return Response_Draft::OK;
}

Response_Draft::Status Server_DraftEvent::submitPacks(const QString &requester,
                                                      const QList<QList<PrereleasePoolCard>> &packs,
                                                      Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    if (!started || !draft) {
        return Response_Draft::NOT_STARTED;
    }
    if (draft->complete()) {
        return Response_Draft::WRONG_PHASE;
    }
    QString why;
    if (!cube.isEmpty()) {
        for (const QList<PrereleasePoolCard> &pack : packs) {
            if (pack.size() != packSize) {
                return Response_Draft::BAD_PACKS;
            }
        }
    }
    const Server_Draft::Status status = draft->submitPacks(requester, packs, &why);
    if (status == Server_Draft::Status::Ok && draft->started()) {
        waveStartedMs = QDateTime::currentMSecsSinceEpoch();
        sendAllStates();
    }
    fill(requester, re);
    switch (status) {
        case Server_Draft::Status::Ok:
            return Response_Draft::OK;
        case Server_Draft::Status::AlreadySubmitted:
            return Response_Draft::ALREADY_SUBMITTED;
        case Server_Draft::Status::UnknownPlayer:
            return Response_Draft::NOT_SEATED;
        case Server_Draft::Status::AlreadyStarted:
            return Response_Draft::ALREADY_STARTED;
        case Server_Draft::Status::BadPacks:
            return Response_Draft::BAD_PACKS;
        default:
            return Response_Draft::WRONG_PHASE;
    }
}

void Server_DraftEvent::pickAbsentSeats()
{
    const QStringList seated = seatedPlayers();
    for (const QString &name : draft->seats()) {
        if (seated.contains(name)) {
            continue;
        }
        // Keep picking for a player who left: a wave they were alone in can pass on and deal them another pack.
        while (!draft->complete() && !draft->hasPickedThisWave(name)) {
            draft->pick(name, 0);
        }
    }
}

Response_Draft::Status
Server_DraftEvent::pick(const QString &requester, const QString &rawPlayer, int cardIndex, Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    if (!started || !draft) {
        return Response_Draft::NOT_STARTED;
    }
    if (draft->complete()) {
        return Response_Draft::WRONG_PHASE;
    }
    const QString player = rawPlayer.isEmpty() ? requester : rawPlayer;
    if (player != requester && requester != hostName) {
        return Response_Draft::NOT_HOST;
    }
    const int beforeRound = draft->packRound();
    const int beforePick = draft->pickNumber();
    const Server_Draft::Status status = draft->pick(player, cardIndex);
    if (status != Server_Draft::Status::Ok) {
        fill(requester, re);
        switch (status) {
            case Server_Draft::Status::UnknownPlayer:
                return Response_Draft::NOT_SEATED;
            case Server_Draft::Status::AlreadyPicked:
                return Response_Draft::ALREADY_PICKED;
            case Server_Draft::Status::BadIndex:
                return Response_Draft::BAD_INDEX;
            default:
                return Response_Draft::WRONG_PHASE;
        }
    }
    pickAbsentSeats();
    afterChange(beforeRound, beforePick, player);
    fill(requester, re);
    return Response_Draft::OK;
}

void Server_DraftEvent::afterChange(int beforeRound, int beforePick, const QString &player)
{
    if (draft->complete()) {
        storePools();
        {
            QReadLocker gamesLocker(&room->gamesLock);
            if (Server_Game *game = room->getGames().value(gameId)) {
                game->setDraftComplete(true);
            }
        }
        sendAllStates();
    } else if (draft->packRound() != beforeRound || draft->pickNumber() != beforePick) {
        waveStartedMs = QDateTime::currentMSecsSinceEpoch();
        sendAllStates();
    } else if (!player.isEmpty()) {
        sendState(player);
    }
}

void Server_DraftEvent::playerLeft(const QString &name)
{
    QMutexLocker locker(&mutex);
    if (!draft || !draft->started() || draft->complete() || !draft->seats().contains(name)) {
        return;
    }
    const int beforeRound = draft->packRound();
    const int beforePick = draft->pickNumber();
    pickAbsentSeats();
    afterChange(beforeRound, beforePick, {});
}

int Server_DraftEvent::secondsLeft() const
{
    if (pickSeconds <= 0 || waveStartedMs <= 0 || !draft || !draft->started() || draft->complete()) {
        return 0;
    }
    const qint64 elapsed = (QDateTime::currentMSecsSinceEpoch() - waveStartedMs) / 1000;
    return static_cast<int>(qMax<qint64>(0, pickSeconds - elapsed));
}

void Server_DraftEvent::storePools()
{
    Server_PrereleasePools &pools = room->getServer()->getPrereleasePools();
    for (const QString &name : draft->seats()) {
        const QList<PrereleasePoolCard> pool = draft->pool(name);
        QString why;
        Server_PrereleasePools::Status status = pools.submit(gameId, name, pool, &why);
        if (status == Server_PrereleasePools::Status::AlreadySubmitted) {
            // The draft's pool is authoritative over a pool a player submitted by hand before it finished.
            pools.clear(gameId, hostName, name);
            status = pools.submit(gameId, name, pool, &why);
        }
    }
}

bool Server_DraftEvent::complete() const
{
    QMutexLocker locker(&mutex);
    return draft && draft->complete();
}

void Server_DraftEvent::status(const QString &requester, Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    fill(requester, re);
}
