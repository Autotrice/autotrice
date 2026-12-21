#include "server_prerelease_event.h"

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "server.h"
#include "server_database_interface.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QMetaObject>
#include <QRandomGenerator>
#include <QTimer>
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>

Server_PrereleaseEvent::Server_PrereleaseEvent(Server_Room *_room,
                                               int _lobbyGameId,
                                               const QString &_hostName,
                                               bool _commanderSealed,
                                               int rounds,
                                               int podSize,
                                               int _roundMinutes,
                                               const QString &_code,
                                               const CommanderLimitedConfig &_commanderLimited)
    : room(_room), lobbyGameId(_lobbyGameId), hostName(_hostName), code(_code), commanderSealed(_commanderSealed),
      roundMinutes(_roundMinutes), commanderLimited(_commanderLimited), event(rounds), podEvent(rounds, podSize),
      randBelow([](int bound) { return static_cast<int>(QRandomGenerator::global()->bounded(bound)); })
{
}

void Server_PrereleaseEvent::setRandom(swiss::RandBelow _randBelow)
{
    QMutexLocker locker(&mutex);
    randBelow = std::move(_randBelow);
}

int Server_PrereleaseEvent::roundNumber() const
{
    QMutexLocker locker(&mutex);
    return commanderSealed ? podEvent.roundNumber() : event.roundNumber();
}

bool Server_PrereleaseEvent::finished() const
{
    QMutexLocker locker(&mutex);
    return commanderSealed ? podEvent.finished() : event.finished();
}

QList<swiss::Standing> Server_PrereleaseEvent::standings() const
{
    QMutexLocker locker(&mutex);
    return commanderSealed ? podEvent.standings() : event.standings();
}

int Server_PrereleaseEvent::matchGameId(int round, int table) const
{
    QMutexLocker locker(&mutex);
    if (round < 1 || round > roundGameIds.size() || table < 1 || table > roundGameIds.at(round - 1).size()) {
        return -1;
    }
    return roundGameIds.at(round - 1).at(table - 1);
}

bool Server_PrereleaseEvent::readLobby(QStringList &players, GameConfig &matchConfig, bool &draftEvent) const
{
    QReadLocker gamesLocker(&room->gamesLock);
    Server_Game *lobby = room->getGames().value(lobbyGameId);
    if (!lobby) {
        return false;
    }
    QMutexLocker gameLocker(&lobby->gameMutex);
    for (Server_AbstractParticipant *participant : lobby->getParticipants().values()) {
        if (!participant->isSpectator()) {
            players.append(QString::fromStdString(participant->getUserInfo()->name()));
        }
    }
    matchConfig.creatorInfo = *lobby->getCreatorInfo();
    matchConfig.description = lobby->getDescription();
    draftEvent = lobby->isDraftEvent();
    return true;
}

Response::ResponseCode Server_PrereleaseEvent::startNextRound(const QString &requester)
{
    QMutexLocker locker(&mutex);
    if (requester != hostName) {
        return Response::RespFunctionNotAllowed;
    }
    const bool roundOpen = commanderSealed ? podEvent.roundOpen() : event.roundOpen();
    const int oldRound = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
    const int maxRounds = commanderSealed ? podEvent.maxRoundCount() : event.maxRoundCount();
    if (roundOpen || oldRound >= maxRounds) {
        return Response::RespContextError;
    }

    QStringList seated;
    GameConfig matchConfig;
    bool draftEvent = false;
    if (!readLobby(seated, matchConfig, draftEvent)) {
        return Response::RespNameNotFound;
    }
    if (oldRound == 0) {
        if (seated.size() < 2) {
            return Response::RespContextError;
        }
        for (const QString &name : seated) {
            if (commanderSealed) {
                podEvent.addPlayer(name);
            } else {
                event.addPlayer(name);
            }
        }
    } else {
        // Leaving the lobby is dropping from the event; the record stays in the standings.
        const QStringList &registered = commanderSealed ? podEvent.players() : event.players();
        for (const QString &name : registered) {
            if (!seated.contains(name)) {
                commanderSealed ? podEvent.drop(name) : event.drop(name);
            }
        }
    }

    QList<QStringList> tables; // each table's players, empty = bye
    if (commanderSealed) {
        const QList<swiss::Pod> pods = podEvent.pairNextRound(randBelow);
        if (pods.isEmpty()) {
            return Response::RespContextError;
        }
        for (const swiss::Pod &pod : pods) {
            tables.append(pod.isBye() ? QStringList() : pod.players);
        }
    } else {
        const QList<swiss::Pairing> pairings = event.pairNextRound(randBelow);
        if (pairings.isEmpty()) {
            return Response::RespContextError;
        }
        for (const swiss::Pairing &table : pairings) {
            tables.append(table.isBye() ? QStringList() : QStringList{table.first, table.second});
        }
    }
    const int round = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
    roundStartedAt = QDateTime::currentDateTimeUtc();

    Server *server = room->getServer();
    matchConfig.spectatorsAllowed = true;
    matchConfig.spectatorsCanTalk = false;
    matchConfig.spectatorsSeeEverything = false;
    matchConfig.shareDecklistsOnLoad = false;
    matchConfig.automateCardEffects = server->getCardScriptLibrary() != nullptr;
    const QString eventName = matchConfig.description;

    QList<int> gameIds;
    for (int i = 0; i < tables.size(); ++i) {
        const QStringList &tablePlayers = tables.at(i);
        if (tablePlayers.isEmpty()) {
            gameIds.append(-1);
            continue;
        }
        GameConfig config = matchConfig;
        config.maxPlayers = tablePlayers.size();
        config.startingLifeTotal = commanderSealed ? 40 : 20;
        config.commanderRules = commanderSealed;
        config.description = QStringLiteral("%1: round %2, table %3").arg(eventName).arg(round).arg(i + 1);
        int gameId = -1;
        Server_Game *game = createMatchGame(config, gameId);
        if (!game) {
            gameIds.append(-1);
            continue;
        }
        game->setPrereleaseMatch(lobbyGameId, tablePlayers, commanderSealed, draftEvent, commanderLimited);
        if (commanderSealed) {
            game->setMatchResultStrategy(new Server_CommanderPodMatchResult(sharedFromThis(), tablePlayers));
        } else {
            game->setMatchResultStrategy(
                new Server_PrereleaseMatchResult(sharedFromThis(), tablePlayers.value(0), tablePlayers.value(1)));
        }
        for (const QString &name : tablePlayers) {
            // A paired player who isn't connected can still join the game from the room's list.
            if (Server_AbstractUserInterface *ui = getUserInterface(name)) {
                ResponseContainer rc(-1);
                game->addPlayer(ui, rc, GameRoleInfo{}, false);
                ui->sendResponseContainer(rc, Response::RespNothing);
            }
        }
        addGameToRoom(game);
        gameIds.append(gameId);
    }
    roundGameIds.append(gameIds);
    persist();
    scheduleRoundTimer(round, roundMinutes * 60);

    sendPairings();
    sendStandings();
    return Response::RespOk;
}

bool Server_PrereleaseEvent::reportResult(const swiss::MatchResult &result)
{
    QMutexLocker locker(&mutex);
    if (!event.report(result)) {
        return false;
    }
    persist();
    sendPairings();
    if (!event.roundOpen()) {
        sendStandings();
    }
    return true;
}

bool Server_PrereleaseEvent::correctResult(const swiss::MatchResult &result)
{
    QMutexLocker locker(&mutex);
    if (!event.correct(result)) {
        return false;
    }
    persist();
    sendPairings();
    sendStandings();
    return true;
}

bool Server_PrereleaseEvent::reportPodResult(const swiss::PodResult &result)
{
    QMutexLocker locker(&mutex);
    if (!podEvent.report(result)) {
        return false;
    }
    persist();
    sendPairings();
    if (!podEvent.roundOpen()) {
        sendStandings();
    }
    return true;
}

bool Server_PrereleaseEvent::correctPodResult(const swiss::PodResult &result)
{
    QMutexLocker locker(&mutex);
    if (!podEvent.correct(result)) {
        return false;
    }
    persist();
    sendPairings();
    sendStandings();
    return true;
}

Response::ResponseCode Server_PrereleaseEvent::setResult(const QString &requester,
                                                         int round,
                                                         int table,
                                                         int winsA,
                                                         int winsB,
                                                         int draws,
                                                         bool agreedDraw,
                                                         const QStringList &winners)
{
    QMutexLocker locker(&mutex);
    if (requester != hostName) {
        return Response::RespFunctionNotAllowed;
    }
    if (commanderSealed) {
        // Only the current round: before the next round pairs, or the final round once it is over.
        if (round < 1 || round != podEvent.roundNumber()) {
            return Response::RespContextError;
        }
        const QList<swiss::Pod> &tables = podEvent.pairings(round);
        if (table < 1 || table > tables.size() || tables.at(table - 1).isBye()) {
            return Response::RespContextError;
        }
        const swiss::Pod &pod = tables.at(table - 1);
        for (const QString &winner : winners) {
            if (!pod.players.contains(winner)) {
                return Response::RespContextError;
            }
        }
        if (winners.size() > 1 || (winners.isEmpty() && !agreedDraw)) {
            return Response::RespContextError;
        }
        const swiss::PodResult result{pod.players, winners, agreedDraw};
        if (!podEvent.report(result) && !podEvent.correct(result)) {
            return Response::RespContextError;
        }
        persist();
        sendPairings();
        sendStandings();
        return Response::RespOk;
    }
    // Only the current round: before the next round pairs, or the final round once it is over.
    if (round < 1 || round != event.roundNumber()) {
        return Response::RespContextError;
    }
    const QList<swiss::Pairing> &tables = event.pairings(round);
    if (table < 1 || table > tables.size() || tables.at(table - 1).isBye()) {
        return Response::RespContextError;
    }
    const int maxGames = Server_PrereleaseMatchResult::kMaxGames;
    const int maxWins = Server_PrereleaseMatchResult::kWinsNeeded;
    if (winsA < 0 || winsB < 0 || draws < 0 || winsA > maxWins || winsB > maxWins || winsA + winsB + draws > maxGames) {
        return Response::RespContextError;
    }
    const swiss::Pairing &pairing = tables.at(table - 1);
    const swiss::MatchResult result{pairing.first, pairing.second, winsA, winsB, draws, agreedDraw};
    if (!event.report(result) && !event.correct(result)) {
        return Response::RespContextError;
    }
    persist();
    sendPairings();
    sendStandings();
    return Response::RespOk;
}

Response::ResponseCode Server_PrereleaseEvent::setTradingWindow(const QString &requester, bool open)
{
    QMutexLocker locker(&mutex);
    if (requester != hostName) {
        return Response::RespFunctionNotAllowed;
    }
    tradingWindowOpen = open;
    room->getServer()->getPrereleasePools().setTradingWindow(lobbyGameId, open);
    persist();
    Event_PrereleaseTradingWindow notice;
    notice.set_open(open);
    sendToLobby(notice);
    return Response::RespOk;
}

Server_Game *Server_PrereleaseEvent::createMatchGame(const GameConfig &config, int &outGameId)
{
    outGameId = room->getServer()->getDatabaseInterface()->getNextGameId();
    if (outGameId == -1) {
        return nullptr;
    }
    GameConfig withId = config;
    withId.gameId = outGameId;
    return new Server_Game(withId, room);
}

Server_AbstractUserInterface *Server_PrereleaseEvent::getUserInterface(const QString &playerName)
{
    QReadLocker usersLocker(&room->usersLock);
    return room->getUser(playerName);
}

void Server_PrereleaseEvent::addGameToRoom(Server_Game *game)
{
    room->addGame(game);
}

void Server_PrereleaseEvent::sendToLobby(const ::google::protobuf::Message &gameEvent) const
{
    QReadLocker gamesLocker(&room->gamesLock);
    if (Server_Game *lobby = room->getGames().value(lobbyGameId)) {
        lobby->sendGameEventContainer(lobby->prepareGameEvent(gameEvent, -1));
    }
}

void Server_PrereleaseEvent::sendPairings() const
{
    Event_PrereleasePairings pairingsEvent;
    const int round = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
    pairingsEvent.set_round(round);
    pairingsEvent.set_max_rounds(commanderSealed ? podEvent.maxRoundCount() : event.maxRoundCount());
    if (roundStartedAt.isValid() && roundMinutes > 0) {
        pairingsEvent.set_round_end_time(roundStartedAt.toSecsSinceEpoch() + qint64(roundMinutes) * 60);
    }
    if (commanderSealed) {
        const QList<swiss::Pod> &tables = podEvent.pairings(round);
        for (int i = 0; i < tables.size(); ++i) {
            ServerInfo_PrereleaseTable *table = pairingsEvent.add_tables();
            table->set_table(i + 1);
            for (const QString &name : tables.at(i).players) {
                table->add_players(name.toStdString());
            }
            table->set_game_id(roundGameIds.at(round - 1).value(i, -1));
            table->set_has_result(podEvent.hasResult(round, tables.at(i).players.first()));
        }
    } else {
        const QList<swiss::Pairing> &tables = event.pairings(round);
        for (int i = 0; i < tables.size(); ++i) {
            ServerInfo_PrereleaseTable *table = pairingsEvent.add_tables();
            table->set_table(i + 1);
            table->set_player_a(tables.at(i).first.toStdString());
            table->set_player_b(tables.at(i).second.toStdString());
            table->set_game_id(roundGameIds.at(round - 1).value(i, -1));
            table->set_has_result(event.hasResult(round, tables.at(i).first));
        }
    }
    {
        QMutexLocker sentLocker(&sentMutex);
        sentPairings = pairingsEvent;
        hasSent = true;
    }
    sendToLobby(pairingsEvent);
}

void Server_PrereleaseEvent::sendStandings() const
{
    Event_PrereleaseStandings standingsEvent;
    standingsEvent.set_round(commanderSealed ? podEvent.roundNumber() : event.roundNumber());
    standingsEvent.set_finished(commanderSealed ? podEvent.finished() : event.finished());
    const QList<swiss::Standing> table = commanderSealed ? podEvent.standings() : event.standings();
    for (int i = 0; i < table.size(); ++i) {
        const swiss::Standing &s = table.at(i);
        ServerInfo_PrereleaseStanding *line = standingsEvent.add_standings();
        line->set_rank(i + 1);
        line->set_name(s.name.toStdString());
        line->set_match_points(s.matchPoints);
        line->set_matches_played(s.matchesPlayed);
        line->set_opponent_match_win_percent(s.opponentMatchWinPercent);
        line->set_game_win_percent(s.gameWinPercent);
        line->set_opponent_game_win_percent(s.opponentGameWinPercent);
        line->set_dropped(s.dropped);
    }
    {
        QMutexLocker sentLocker(&sentMutex);
        sentStandings = standingsEvent;
    }
    sendToLobby(standingsEvent);
}

bool Server_PrereleaseEvent::lastSent(Event_PrereleasePairings &pairings, Event_PrereleaseStandings &standings) const
{
    QMutexLocker sentLocker(&sentMutex);
    if (!hasSent) {
        return false;
    }
    pairings = sentPairings;
    standings = sentStandings;
    return true;
}

void Server_PrereleaseEvent::persist() const
{
    Server *server = room->getServer();
    Server_PrereleaseStore::SavedEvent record;
    record.code = code;
    record.host = hostName;
    record.commanderSealed = commanderSealed;
    record.rounds = commanderSealed ? podEvent.maxRoundCount() : event.maxRoundCount();
    record.podSize = podEvent.maxPodCount();
    record.roundMinutes = roundMinutes;
    record.pools = server->getPrereleasePools().poolsByCode().value(code);
    QJsonObject engine;
    engine.insert("event", event.toJson());
    engine.insert("pod", podEvent.toJson());
    if (roundStartedAt.isValid()) {
        engine.insert("roundStartedAt", static_cast<double>(roundStartedAt.toSecsSinceEpoch()));
    }
    engine.insert("tradingWindow", tradingWindowOpen);
    record.engine = engine;
    server->getPrereleaseStore().save(record);
}

void Server_PrereleaseEvent::restoreEngine(const QJsonObject &state)
{
    QMutexLocker locker(&mutex);
    if (state.contains("event")) {
        event = swiss::Event::fromJson(state.value("event").toObject());
    }
    if (state.contains("pod")) {
        podEvent = swiss::PodEvent::fromJson(state.value("pod").toObject());
    }
    const qint64 startedAt = static_cast<qint64>(state.value("roundStartedAt").toDouble());
    if (startedAt > 0) {
        roundStartedAt = QDateTime::fromSecsSinceEpoch(startedAt);
    }
    tradingWindowOpen = state.value("tradingWindow").toBool();
    room->getServer()->getPrereleasePools().setTradingWindow(lobbyGameId, tradingWindowOpen);
    // The resumed round's old games are gone: their tables keep -1 and the host records results.
    roundGameIds.clear();
    const int roundCount = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
    for (int round = 1; round <= roundCount; ++round) {
        const int tables = commanderSealed ? podEvent.pairings(round).size() : event.pairings(round).size();
        QList<int> ids;
        for (int i = 0; i < tables; ++i) {
            ids.append(-1);
        }
        roundGameIds.append(ids);
    }
    sendPairings();
    sendStandings();

    // A resumed open round keeps its clock: enforce what is left of it.
    const bool open = commanderSealed ? podEvent.roundOpen() : event.roundOpen();
    if (open && roundStartedAt.isValid()) {
        const qint64 left = qint64(roundMinutes) * 60 - roundStartedAt.secsTo(QDateTime::currentDateTimeUtc());
        const int round = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
        scheduleRoundTimer(round, static_cast<int>(qBound<qint64>(0, left, qint64(roundMinutes) * 60)));
    }
}

void Server_PrereleaseEvent::scheduleRoundTimer(int round, int seconds)
{
    const QSharedPointer<Server_PrereleaseEvent> self = sharedFromThis();
    if (!self) {
        return;
    }
    QTimer::singleShot(qMax(0, seconds) * 1000, room, [weak = QWeakPointer<Server_PrereleaseEvent>(self), round] {
        if (const QSharedPointer<Server_PrereleaseEvent> event = weak.toStrongRef()) {
            event->onRoundTimeUp(round);
        }
    });
}

void Server_PrereleaseEvent::closeMatchGame(int gameId)
{
    if (gameId < 0) {
        return;
    }
    QReadLocker gamesLocker(&room->gamesLock);
    if (Server_Game *game = room->getGames().value(gameId)) {
        game->forceClose();
    }
}

void Server_PrereleaseEvent::onRoundTimeUp(int round)
{
    QMutexLocker locker(&mutex);
    const int current = commanderSealed ? podEvent.roundNumber() : event.roundNumber();
    const bool open = commanderSealed ? podEvent.roundOpen() : event.roundOpen();
    if (round < 1 || round != current || !open) {
        return; // a late timer, or the round already finished
    }
    const QList<int> gameIds = roundGameIds.value(round - 1);
    if (commanderSealed) {
        const QList<swiss::Pod> tables = podEvent.pairings(round);
        for (int i = 0; i < tables.size(); ++i) {
            const swiss::Pod &pod = tables.at(i);
            if (pod.isBye() || podEvent.hasResult(round, pod.players.first())) {
                continue;
            }
            podEvent.report({pod.players, {}, true});
            closeMatchGame(gameIds.value(i, -1));
        }
    } else {
        const QList<swiss::Pairing> tables = event.pairings(round);
        for (int i = 0; i < tables.size(); ++i) {
            const swiss::Pairing &pair = tables.at(i);
            if (pair.isBye() || event.hasResult(round, pair.first)) {
                continue;
            }
            event.report({pair.first, pair.second, 0, 0, 0, true});
            closeMatchGame(gameIds.value(i, -1));
        }
    }
    persist();
    sendPairings();
    sendStandings();
}

Server_PrereleaseMatchResult::Server_PrereleaseMatchResult(QWeakPointer<Server_PrereleaseEvent> _event,
                                                           const QString &_playerA,
                                                           const QString &_playerB)
    : event(std::move(_event)), playerA(_playerA), playerB(_playerB)
{
}

bool Server_PrereleaseMatchResult::onGameFinished(Server_Game *game, int playing, Server_AbstractPlayer *lastPlayer)
{
    if (decided) {
        return true;
    }
    const QString winner =
        playing == 1 && lastPlayer ? QString::fromStdString(lastPlayer->getUserInfo()->name()) : QString();
    if (winner == playerA) {
        ++winsA;
    } else if (winner == playerB) {
        ++winsB;
    } else {
        ++draws; // nobody left standing: a drawn game
    }
    const int games = winsA + winsB + draws;
    decided = winsA >= kWinsNeeded || winsB >= kWinsNeeded || games >= kMaxGames;
    sendScore(game);
    if (decided) {
        deliver();
    }
    return decided;
}

void Server_PrereleaseMatchResult::agreeDraw(Server_Game *game)
{
    if (decided) {
        return;
    }
    decided = true;
    agreed = true;
    sendScore(game);
    deliver();
}

void Server_PrereleaseMatchResult::sendScore(Server_Game *game) const
{
    Event_MatchScore score;
    for (const auto &[name, wins] : {std::pair{playerA, winsA}, std::pair{playerB, winsB}}) {
        ServerInfo_MatchScoreLine *line = score.add_players();
        line->set_player_name(name.toStdString());
        line->set_wins(wins);
    }
    score.set_draws(draws);
    score.set_games_played(winsA + winsB + draws);
    score.set_decided(decided);
    score.set_agreed_draw(agreed);
    game->sendGameEventContainer(game->prepareGameEvent(score, -1));
}

void Server_PrereleaseMatchResult::deliver() const
{
    const QSharedPointer<Server_PrereleaseEvent> strong = event.toStrongRef();
    if (!strong) {
        return; // the event lobby closed: nobody to tell
    }
    QMetaObject::invokeMethod(
        strong->getRoom(),
        [weak = event, matchResult = result()] {
            if (const QSharedPointer<Server_PrereleaseEvent> e = weak.toStrongRef()) {
                e->reportResult(matchResult);
            }
        },
        Qt::QueuedConnection);
}

Server_CommanderPodMatchResult::Server_CommanderPodMatchResult(QWeakPointer<Server_PrereleaseEvent> _event,
                                                               const QStringList &_players)
    : event(std::move(_event)), players(_players)
{
}

bool Server_CommanderPodMatchResult::onGameFinished(Server_Game *game, int playing, Server_AbstractPlayer *lastPlayer)
{
    if (decided) {
        return true;
    }
    decided = true;
    const QString winner =
        playing == 1 && lastPlayer ? QString::fromStdString(lastPlayer->getUserInfo()->name()) : QString();

    Event_MatchScore score;
    for (const QString &name : players) {
        ServerInfo_MatchScoreLine *line = score.add_players();
        line->set_player_name(name.toStdString());
        line->set_wins(name == winner ? 1 : 0);
    }
    if (winner.isEmpty()) {
        score.set_draws(1);
    }
    score.set_games_played(1);
    score.set_decided(true);
    score.set_agreed_draw(false);
    game->sendGameEventContainer(game->prepareGameEvent(score, -1));

    deliver({players, winner.isEmpty() ? QStringList() : QStringList{winner}, winner.isEmpty()});
    return true;
}

void Server_CommanderPodMatchResult::agreeDraw(Server_Game *game)
{
    if (decided) {
        return;
    }
    decided = true;
    Event_MatchScore score;
    for (const QString &name : players) {
        ServerInfo_MatchScoreLine *line = score.add_players();
        line->set_player_name(name.toStdString());
        line->set_wins(0);
    }
    score.set_draws(1);
    score.set_games_played(1);
    score.set_decided(true);
    score.set_agreed_draw(true);
    game->sendGameEventContainer(game->prepareGameEvent(score, -1));
    deliver({players, QStringList(), true});
}

void Server_CommanderPodMatchResult::deliver(const swiss::PodResult &result) const
{
    const QSharedPointer<Server_PrereleaseEvent> strong = event.toStrongRef();
    if (!strong) {
        return; // the event lobby closed: nobody to tell
    }
    QMetaObject::invokeMethod(
        strong->getRoom(),
        [weak = event, result] {
            if (const QSharedPointer<Server_PrereleaseEvent> e = weak.toStrongRef()) {
                e->reportPodResult(result);
            }
        },
        Qt::QueuedConnection);
}
