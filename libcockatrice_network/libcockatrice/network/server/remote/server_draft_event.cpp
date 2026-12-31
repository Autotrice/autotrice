#include "server_draft_event.h"

#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "server.h"
#include "server_prerelease_event.h"
#include "server_prerelease_pools.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QReadLocker>
#include <QTimer>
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

QList<QStringList> Server_DraftEvent::splitIntoPods(const QStringList &seats)
{
    QList<QStringList> out;
    if (seats.isEmpty()) {
        return out;
    }
    const int count = (seats.size() + Server_Draft::kMaxSeats - 1) / Server_Draft::kMaxSeats;
    const int base = seats.size() / count;
    const int extra = seats.size() % count;
    int at = 0;
    for (int i = 0; i < count; ++i) {
        const int size = base + (i < extra ? 1 : 0);
        out.append(seats.mid(at, size));
        at += size;
    }
    return out;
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

int Server_DraftEvent::podOf(const QString &player) const
{
    for (size_t i = 0; i < pods.size(); ++i) {
        if (pods[i].draft->seats().contains(player)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Server_DraftEvent::allComplete() const
{
    if (pods.empty()) {
        return false;
    }
    for (const Pod &pod : pods) {
        if (!pod.draft->complete()) {
            return false;
        }
    }
    return true;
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
    const int podIndex = podOf(player);
    if (podIndex < 0) {
        return; // left the lobby
    }
    const int playerId = playerIdOf(player);
    if (playerId < 0) {
        return;
    }
    Event_DraftState state;
    fillState(pods[podIndex].draft.get(), player, secondsLeft(podIndex), state);
    QReadLocker gamesLocker(&room->gamesLock);
    if (Server_Game *game = room->getGames().value(gameId)) {
        game->sendGameEventContainer(game->prepareGameEvent(state, playerId), GameEventStorageItem::SendToPrivate,
                                     playerId);
    }
}

void Server_DraftEvent::sendPodStates(int podIndex) const
{
    for (const QString &name : pods[podIndex].draft->seats()) {
        sendState(name);
    }
}

void Server_DraftEvent::sendAllStates() const
{
    for (int i = 0; i < static_cast<int>(pods.size()); ++i) {
        sendPodStates(i);
    }
}

void Server_DraftEvent::fill(const QString &player, Response_Draft &re) const
{
    re.set_game_id(gameId);
    if (pods.empty()) {
        re.set_waiting(true);
        return;
    }
    re.set_set_code(setCode.toStdString());
    re.set_packs(packCount);
    for (const Pod &pod : pods) {
        for (const QString &name : pod.draft->seats()) {
            re.add_seat(name.toStdString());
        }
    }
    re.set_pick_seconds(pickSeconds);
    const int podIndex = podOf(player);
    if (podIndex < 0) {
        re.set_waiting(true);
        return;
    }
    fillState(pods[podIndex].draft.get(), player, secondsLeft(podIndex), re);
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
        if (card.name().empty() || Server_PrereleasePools::hasOversizedField(card) || cube.size() >= 2000) {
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
    if (seats.size() < 2) {
        return Response_Draft::BAD_PLAYERS;
    }
    setCode = wanted;
    pods.clear();
    for (const QStringList &podSeats : splitIntoPods(seats)) {
        Pod pod;
        pod.draft = std::make_unique<Server_Draft>(podSeats, packCount);
        pod.waveStartedMs = QDateTime::currentMSecsSinceEpoch();
        pods.push_back(std::move(pod));
    }
    started = true;
    {
        // Lock the roster: only these players may sit in the lobby until the event ends.
        QReadLocker gamesLocker(&room->gamesLock);
        if (Server_Game *game = room->getGames().value(gameId)) {
            game->setDraftSeats(seats);
        }
    }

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
    sendAllStates();
    fill(requester, re);
    return Response_Draft::OK;
}

Response_Draft::Status Server_DraftEvent::submitPacks(const QString &requester,
                                                      const QList<QList<PrereleasePoolCard>> &packs,
                                                      Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    if (!started) {
        return Response_Draft::NOT_STARTED;
    }
    if (allComplete()) {
        return Response_Draft::WRONG_PHASE;
    }
    const int podIndex = podOf(requester);
    if (podIndex < 0) {
        fill(requester, re);
        return Response_Draft::NOT_SEATED;
    }
    QString why;
    if (!cube.isEmpty()) {
        // The packs must be made of the announced cube: a client could otherwise submit any cards.
        QHash<QString, qint64> cubeCounts;
        for (const PrereleasePoolCard &card : cube) {
            cubeCounts[QString::fromStdString(card.name())] += qMax<quint32>(1u, card.count());
        }
        for (const QList<PrereleasePoolCard> &pack : packs) {
            if (pack.size() != packSize) {
                return Response_Draft::BAD_PACKS;
            }
            for (const PrereleasePoolCard &card : pack) {
                auto it = cubeCounts.find(QString::fromStdString(card.name()));
                const quint32 copies = qMax<quint32>(1u, card.count());
                if (it == cubeCounts.end() || static_cast<quint64>(it.value()) < copies) {
                    return Response_Draft::BAD_PACKS;
                }
                it.value() -= copies;
            }
        }
    }
    Server_Draft *draft = pods[podIndex].draft.get();
    const bool wasStarted = draft->started();
    const Server_Draft::Status status = draft->submitPacks(requester, packs, &why);
    if (status == Server_Draft::Status::Ok && !wasStarted && draft->started()) {
        pods[podIndex].waveStartedMs = QDateTime::currentMSecsSinceEpoch();
        sendPodStates(podIndex);
        scheduleTimeout(podIndex);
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
    for (Pod &pod : pods) {
        if (!pod.draft->started() || pod.draft->complete()) {
            continue;
        }
        for (const QString &name : pod.draft->seats()) {
            if (seated.contains(name)) {
                continue;
            }
            // Keep picking for a player who left: a wave they were alone in can pass on and deal them another pack.
            while (!pod.draft->complete() && !pod.draft->hasPickedThisWave(name)) {
                pod.draft->pick(name, 0);
            }
        }
    }
}

Response_Draft::Status
Server_DraftEvent::pick(const QString &requester, const QString &rawPlayer, int cardIndex, Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    if (!started) {
        return Response_Draft::NOT_STARTED;
    }
    if (allComplete()) {
        return Response_Draft::WRONG_PHASE;
    }
    const QString player = rawPlayer.isEmpty() ? requester : rawPlayer;
    if (player != requester && requester != hostName) {
        return Response_Draft::NOT_HOST;
    }
    const int podIndex = podOf(player);
    if (podIndex < 0) {
        fill(requester, re);
        return Response_Draft::NOT_SEATED;
    }
    QList<QPair<int, int>> before; // per pod: pack round and pick
    for (const Pod &pod : pods) {
        before.append({pod.draft->packRound(), pod.draft->pickNumber()});
    }
    const Server_Draft::Status status = pods[podIndex].draft->pick(player, cardIndex);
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
    // pickAbsentSeats can advance or complete other pods too: each changed pod needs its state push and a
    // new clock, not just the picker's.
    for (int i = 0; i < static_cast<int>(pods.size()); ++i) {
        afterChange(i, before.at(i).first, before.at(i).second, i == podIndex ? player : QString());
    }
    fill(requester, re);
    return Response_Draft::OK;
}

void Server_DraftEvent::afterChange(int podIndex, int beforeRound, int beforePick, const QString &player)
{
    Pod &pod = pods[podIndex];
    if (pod.draft->complete()) {
        if (allComplete()) {
            storePools();
            {
                QReadLocker gamesLocker(&room->gamesLock);
                if (Server_Game *game = room->getGames().value(gameId)) {
                    game->setDraftComplete(true);
                }
            }
            // A regular draft event pairs round 1 now. Players stay in the lobby to build their decks: the
            // event panel only offers the table, it doesn't send them there.
            QMetaObject::invokeMethod(
                room,
                [room = room, id = gameId, host = hostName] {
                    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(id);
                    const QSharedPointer<Server_DraftEvent> draft = room->getDraftEvent(id);
                    if (event && draft && draft->complete()) {
                        event->startNextRound(host);
                    }
                },
                Qt::QueuedConnection);
        }
        sendPodStates(podIndex);
    } else if (pod.draft->packRound() != beforeRound || pod.draft->pickNumber() != beforePick) {
        pod.waveStartedMs = QDateTime::currentMSecsSinceEpoch();
        sendPodStates(podIndex);
        scheduleTimeout(podIndex);
    } else if (!player.isEmpty()) {
        sendState(player);
    }
}

void Server_DraftEvent::playerLeft(const QString &name)
{
    QMutexLocker locker(&mutex);
    if (!started || pods.empty()) {
        return;
    }
    QList<QPair<int, int>> before; // per pod: pack round and pick
    for (const Pod &pod : pods) {
        before.append({pod.draft->packRound(), pod.draft->pickNumber()});
    }
    pickAbsentSeats();
    for (int i = 0; i < static_cast<int>(pods.size()); ++i) {
        afterChange(i, before.at(i).first, before.at(i).second, {});
    }
}

void Server_DraftEvent::scheduleTimeout(int podIndex)
{
    if (pickSeconds <= 0) {
        return;
    }
    QTimer::singleShot(pickSeconds * 1000, room, [room = room, id = gameId, podIndex] {
        if (const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(id)) {
            event->clockExpired(podIndex);
        }
    });
}

void Server_DraftEvent::clockExpired(int podIndex)
{
    QMutexLocker locker(&mutex);
    if (podIndex < 0 || podIndex >= static_cast<int>(pods.size()) || secondsLeft(podIndex) > 0) {
        return; // a newer wave already armed its own timer
    }
    expireWaveLocked(podIndex);
}

void Server_DraftEvent::expireWave(int podIndex)
{
    QMutexLocker locker(&mutex);
    expireWaveLocked(podIndex);
}

void Server_DraftEvent::expireWaveLocked(int podIndex)
{
    if (podIndex < 0 || podIndex >= static_cast<int>(pods.size())) {
        return;
    }
    Pod &pod = pods[podIndex];
    if (!pod.draft->started() || pod.draft->complete()) {
        return;
    }
    const int beforeRound = pod.draft->packRound();
    const int beforePick = pod.draft->pickNumber();
    // Snapshot the seats missing this wave: the last of them completes it, which resets pickedThisWave and
    // passes the packs. Iterating the live seats would then auto-pick the following wave for every later seat,
    // whose clock never expired.
    QStringList missing;
    for (const QString &name : pod.draft->seats()) {
        if (!pod.draft->hasPickedThisWave(name)) {
            missing.append(name);
        }
    }
    for (const QString &name : missing) {
        if (!pod.draft->complete()) {
            pod.draft->pick(name, 0);
        }
    }
    afterChange(podIndex, beforeRound, beforePick, {});
}

int Server_DraftEvent::secondsLeft(int podIndex) const
{
    const Pod &pod = pods[podIndex];
    if (pickSeconds <= 0 || pod.waveStartedMs <= 0 || !pod.draft->started() || pod.draft->complete()) {
        return 0;
    }
    const qint64 elapsed = (QDateTime::currentMSecsSinceEpoch() - pod.waveStartedMs) / 1000;
    return static_cast<int>(qMax<qint64>(0, pickSeconds - elapsed));
}

void Server_DraftEvent::storePools()
{
    Server_PrereleasePools &pools = room->getServer()->getPrereleasePools();
    for (const Pod &pod : pods) {
        for (const QString &name : pod.draft->seats()) {
            const QList<PrereleasePoolCard> pool = pod.draft->pool(name);
            QString why;
            Server_PrereleasePools::Status status = pools.submit(gameId, name, pool, &why);
            if (status == Server_PrereleasePools::Status::AlreadySubmitted) {
                // The draft's pool is authoritative over a pool a player submitted by hand before it finished.
                // Clear as the event's actual host: the lobby's host may have changed since it was created.
                pools.clear(gameId, pools.hostOf(gameId), name);
                status = pools.submit(gameId, name, pool, &why);
            }
            if (status != Server_PrereleasePools::Status::Ok) {
                qWarning("draft pool for %s not stored (%d): %s", qPrintable(name), static_cast<int>(status),
                         qPrintable(why));
            }
        }
    }
}

bool Server_DraftEvent::complete() const
{
    QMutexLocker locker(&mutex);
    return started && allComplete();
}

void Server_DraftEvent::status(const QString &requester, Response_Draft &re)
{
    QMutexLocker locker(&mutex);
    fill(requester, re);
}
