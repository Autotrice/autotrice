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
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>

namespace
{
constexpr int kRounds = 3;
}

Server_PrereleaseEvent::Server_PrereleaseEvent(Server_Room *_room, int _lobbyGameId, const QString &_hostName)
    : room(_room), lobbyGameId(_lobbyGameId), hostName(_hostName), event(kRounds),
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
    return event.roundNumber();
}

bool Server_PrereleaseEvent::finished() const
{
    QMutexLocker locker(&mutex);
    return event.finished();
}

QList<swiss::Standing> Server_PrereleaseEvent::standings() const
{
    QMutexLocker locker(&mutex);
    return event.standings();
}

int Server_PrereleaseEvent::matchGameId(int round, int table) const
{
    QMutexLocker locker(&mutex);
    if (round < 1 || round > roundGameIds.size() || table < 1 || table > roundGameIds.at(round - 1).size()) {
        return -1;
    }
    return roundGameIds.at(round - 1).at(table - 1);
}

bool Server_PrereleaseEvent::readLobby(QStringList &players, GameConfig &matchConfig) const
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
    return true;
}

Response::ResponseCode Server_PrereleaseEvent::startNextRound(const QString &requester)
{
    if (requester != hostName) {
        return Response::RespFunctionNotAllowed;
    }
    QMutexLocker locker(&mutex);
    if (event.roundOpen() || event.roundNumber() >= event.maxRoundCount()) {
        return Response::RespContextError;
    }

    QStringList seated;
    GameConfig matchConfig;
    if (!readLobby(seated, matchConfig)) {
        return Response::RespNameNotFound;
    }
    if (event.roundNumber() == 0) {
        if (seated.size() < 2) {
            return Response::RespContextError;
        }
        for (const QString &name : seated) {
            event.addPlayer(name);
        }
    } else {
        // Leaving the lobby is dropping from the event; the record stays in the standings.
        for (const QString &name : event.players()) {
            if (!seated.contains(name)) {
                event.drop(name);
            }
        }
    }

    const QList<swiss::Pairing> pairings = event.pairNextRound(randBelow);
    if (pairings.isEmpty()) {
        return Response::RespContextError;
    }
    const int round = event.roundNumber();

    Server *server = room->getServer();
    matchConfig.maxPlayers = 2;
    matchConfig.spectatorsAllowed = true;
    matchConfig.spectatorsCanTalk = false;
    matchConfig.spectatorsSeeEverything = false;
    matchConfig.startingLifeTotal = 20;
    matchConfig.shareDecklistsOnLoad = false;
    matchConfig.commanderRules = false;
    matchConfig.automateCardEffects = server->getCardScriptLibrary() != nullptr;
    const QString eventName = matchConfig.description;

    QList<int> gameIds;
    for (int i = 0; i < pairings.size(); ++i) {
        const swiss::Pairing &table = pairings.at(i);
        if (table.isBye()) {
            gameIds.append(-1);
            continue;
        }
        GameConfig config = matchConfig;
        config.description = QStringLiteral("%1: round %2, table %3").arg(eventName).arg(round).arg(i + 1);
        int gameId = -1;
        Server_Game *game = createMatchGame(config, gameId);
        if (!game) {
            gameIds.append(-1);
            continue;
        }
        game->setPrereleaseMatch(lobbyGameId, {table.first, table.second});
        game->setMatchResultStrategy(new Server_PrereleaseMatchResult(sharedFromThis(), table.first, table.second));
        for (const QString &name : {table.first, table.second}) {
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
    sendStandings();
    return true;
}

Response::ResponseCode Server_PrereleaseEvent::setResult(const QString &requester,
                                                         int round,
                                                         int table,
                                                         int winsA,
                                                         int winsB,
                                                         int draws,
                                                         bool agreedDraw)
{
    if (requester != hostName) {
        return Response::RespFunctionNotAllowed;
    }
    QMutexLocker locker(&mutex);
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
    sendStandings();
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
    const int round = event.roundNumber();
    pairingsEvent.set_round(round);
    pairingsEvent.set_max_rounds(event.maxRoundCount());
    const QList<swiss::Pairing> &tables = event.pairings(round);
    for (int i = 0; i < tables.size(); ++i) {
        ServerInfo_PrereleaseTable *table = pairingsEvent.add_tables();
        table->set_table(i + 1);
        table->set_player_a(tables.at(i).first.toStdString());
        table->set_player_b(tables.at(i).second.toStdString());
        table->set_game_id(roundGameIds.at(round - 1).value(i, -1));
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
    standingsEvent.set_round(event.roundNumber());
    standingsEvent.set_finished(event.finished());
    const QList<swiss::Standing> table = event.standings();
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
