#include "server_shortcut.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "server_abstract_participant.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_journal.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QMap>
#include <QStringList>
#include <libcockatrice/protocol/pb/command_propose_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_stop_shortcut.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
/// What a run changed, per player. Only public facts: sizes of zones and the names of permanents that are face up.
struct PlayerSnap
{
    QString name;
    bool hasLife = false;
    int life = 0;
    QMap<QString, int> sizes;
    QMap<QString, int> permanents;
};

QMap<int, PlayerSnap> snapshot(const Server_Game *game)
{
    QMap<int, PlayerSnap> out;
    const QMap<int, Server_AbstractPlayer *> players = game->getPlayers();
    for (Server_AbstractPlayer *base : players) {
        PlayerSnap snap;
        snap.name = QString::fromStdString(base->getUserInfo()->name());
        if (const auto *player = qobject_cast<Server_Player *>(base); player && player->hasLifeCounter()) {
            snap.hasLife = true;
            snap.life = player->getLifeTotal();
        }
        for (const char *zone : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::GRAVE, ZoneNames::STACK}) {
            const Server_CardZone *z = base->getZones().value(zone, nullptr);
            snap.sizes[QString::fromLatin1(zone)] = z ? int(z->getCards().size()) : 0;
        }
        if (const Server_CardZone *table = base->getZones().value(ZoneNames::TABLE, nullptr)) {
            for (const Server_Card *card : table->getCards()) {
                ++snap.permanents[effecthandlers::nameOf(card)];
            }
        }
        out.insert(base->getPlayerId(), snap);
    }
    return out;
}

QString summarize(const QMap<int, PlayerSnap> &before, const QMap<int, PlayerSnap> &after)
{
    QStringList parts;
    for (auto it = after.begin(); it != after.end(); ++it) {
        const PlayerSnap &a = it.value();
        const PlayerSnap b = before.value(it.key(), a);
        QStringList changes;
        if (a.hasLife && a.life != b.life) {
            changes << QStringLiteral("life %1 to %2").arg(b.life).arg(a.life);
        }
        static const QList<QPair<QString, QString>> labels = {{ZoneNames::HAND, QStringLiteral("hand")},
                                                              {ZoneNames::DECK, QStringLiteral("library")},
                                                              {ZoneNames::GRAVE, QStringLiteral("graveyard")},
                                                              {ZoneNames::STACK, QStringLiteral("stack")}};
        for (const auto &[zone, label] : labels) {
            if (a.sizes.value(zone) != b.sizes.value(zone)) {
                changes << QStringLiteral("%1 %2 to %3").arg(label).arg(b.sizes.value(zone)).arg(a.sizes.value(zone));
            }
        }
        QStringList names = a.permanents.keys() + b.permanents.keys();
        names.removeDuplicates();
        names.sort();
        for (const QString &name : names) {
            const int delta = a.permanents.value(name) - b.permanents.value(name);
            if (delta != 0) {
                changes << QStringLiteral("%1%2 %3").arg(delta > 0 ? "+" : "").arg(delta).arg(name);
            }
        }
        if (!changes.isEmpty()) {
            parts << QStringLiteral("%1: %2").arg(a.name, changes.join(QStringLiteral(", ")));
        }
    }
    return parts.isEmpty() ? QStringLiteral("no visible change") : parts.join(QStringLiteral("; "));
}

Response::ResponseCode refuse(Server_Game *game,
                              Server_AbstractParticipant *who,
                              GameEventStorage &ges,
                              const QString &name,
                              const QString &reason,
                              Response::ResponseCode code = Response::RespContextError)
{
    gaplog::noteResolveGap(game, QStringLiteral("refused:shortcut"), name, {}, {}, reason, QStringLiteral("shortcut"));
    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::SHORTCUT_REFUSED);
    event.set_card_name(name.toStdString());
    event.set_reason(reason.toStdString());
    game->enqueueRefusal(event, who->getPlayerId(), nullptr, ges);
    return code;
}

int alivePlayers(const Server_Game *game)
{
    int alive = 0;
    for (const Server_AbstractPlayer *player : game->getPlayers()) {
        alive += player->getConceded() ? 0 : 1;
    }
    return alive;
}

/// Every card the command names is still the object the journal saw.
bool refsHold(const Server_Game *game, const JournalEntry &entry)
{
    for (const JournalRef &ref : entry.refs) {
        const Server_AbstractPlayer *player = game->getPlayer(ref.playerId);
        Server_CardZone *zone = player ? player->getZones().value(ref.zone, nullptr) : nullptr;
        const Server_Card *card = zone ? zone->getCard(ref.cardId) : nullptr;
        if (!card || serverrules::publicIdentityOf(card).name != ref.name ||
            card->getZoneChanges() != ref.zoneChanges) {
            return false;
        }
    }
    return true;
}
} // namespace

namespace shortcut
{
Response::ResponseCode propose(Server_AbstractParticipant *who,
                               const Command_ProposeShortcut &cmd,
                               ResponseContainer &rc,
                               GameEventStorage &ges)
{
    Server_Game *game = who->getGame();
    ServerJournal &journal = game->getJournal();
    if (who->isSpectator()) {
        return refuse(game, who, ges, {}, QStringLiteral("spectators cannot repeat commands"),
                      Response::RespFunctionNotAllowed);
    }
    if (!game->getGameStarted()) {
        return refuse(game, who, ges, {}, QStringLiteral("the game has not started"), Response::RespGameNotStarted);
    }
    if (ges.getForcedByJudge() != -1) {
        return refuse(game, who, ges, {}, QStringLiteral("a judge cannot repeat commands for a player"),
                      Response::RespFunctionNotAllowed);
    }
    journal.expire(game);
    if (!game->getAutomateCardEffects()) {
        return refuse(game, who, ges, {}, QStringLiteral("card effects are not automated in this game"));
    }
    if (journal.running) {
        return refuse(game, who, ges, {}, QStringLiteral("a shortcut is already running"));
    }
    if (game->getPendingResolve()) {
        return refuse(game, who, ges, {}, QStringLiteral("a question is waiting for an answer"));
    }
    const int first = cmd.first_journal_index();
    const int last = cmd.last_journal_index();
    if (first >= 0 && last >= 0 && first != last) {
        return refuse(game, who, ges, {}, QStringLiteral("only a single command can repeat"));
    }
    const int index = first >= 0 ? first : (last >= 0 ? last : journal.size() - 1);
    const JournalEntry *found = journal.at(index);
    if (!found) {
        return refuse(game, who, ges, {}, QStringLiteral("no such command in this turn's journal"));
    }
    const JournalEntry entry = *found; // the journal is not touched while the run goes
    if (entry.senderId != who->getPlayerId()) {
        // Journal is per game: never name another player's (possibly face-down) card.
        return refuse(game, who, ges, {}, QStringLiteral("only your own commands can repeat"));
    }
    if (cmd.iterations() == 0) {
        return refuse(game, who, ges, entry.cardName, QStringLiteral("no repeats were asked for"));
    }
    if (!refsHold(game, entry)) {
        return refuse(game, who, ges, entry.cardName,
                      QStringLiteral("a card the command names is no longer the same object"));
    }
    const int limit = game->getRoom() && game->getRoom()->getServer()
                          ? game->getRoom()->getServer()->getShortcutIterationLimit()
                          : 1000;
    const int wanted = int(qMin<quint32>(cmd.iterations(), quint32(limit)));

    const int playerId = who->getPlayerId();
    const int playersBefore = alivePlayers(game);
    const int recordsBefore = game->getResolvesRecorded();
    const QMap<int, PlayerSnap> before = snapshot(game);
    journal.running = true;
    journal.stopRequested = false;
    int done = 0;
    QString why;
    while (done < wanted) {
        if (!refsHold(game, entry)) {
            why = QStringLiteral("the card it names is no longer the same object");
            break;
        }
        const QList<QPair<int, int>> offersBefore = ServerJournal::offerKeys(game);
        GameCommand again = entry.command;
        if (again.HasExtension(Command_ResolveCard::ext)) {
            // The count the client saw was for its own click; every repeat meets a smaller group.
            again.MutableExtension(Command_ResolveCard::ext)->clear_expected_offer_count();
        }
        const Response::ResponseCode response = who->processGameCommand(again, rc, ges);
        if (response != Response::RespOk) {
            why = QStringLiteral("repeat %1 was refused").arg(done + 1);
            break;
        }
        ++done;
        if (journal.afterIterationForTest) {
            journal.afterIterationForTest(done);
        }
        if (!game->getGameStarted() || game->getParticipants().value(playerId, nullptr) != who ||
            alivePlayers(game) != playersBefore) {
            why = QStringLiteral("a player left");
            break;
        }
        if (journal.stopRequested) {
            why = QStringLiteral("stopped by a player");
            break;
        }
        int newOffers = 0;
        for (const QPair<int, int> &key : ServerJournal::offerKeys(game)) {
            if (!offersBefore.contains(key)) {
                ++newOffers;
            }
        }
        if (game->getPendingResolve()) {
            why = QStringLiteral("repeat %1 opened a question").arg(done);
            break;
        }
        if (newOffers > entry.newOffers) {
            why = QStringLiteral("repeat %1 put a new offer on a stack").arg(done);
            break;
        }
    }
    journal.running = false;
    journal.stopRequested = false;
    if (why.isEmpty()) {
        why = done < int(cmd.iterations()) ? QStringLiteral("limited to %1 repeats").arg(limit)
                                           : QStringLiteral("all repeats done");
    }
    // The records the run made become one, so one undo takes it back.
    game->foldResolveRecords(game->getResolvesRecorded() - recordsBefore);

    Event_GameLogNotice event;
    event.set_notice_type(Event_GameLogNotice::SHORTCUT_DONE);
    event.set_card_name(entry.cardName.toStdString());
    event.set_value(done);
    event.set_reason(QStringLiteral("%1; %2").arg(why, summarize(before, snapshot(game))).toStdString());
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

Response::ResponseCode
stop(Server_AbstractParticipant *who, const Command_StopShortcut & /*cmd*/, GameEventStorage &ges)
{
    if (who->isSpectator()) {
        return refuse(who->getGame(), who, ges, {}, QStringLiteral("spectators cannot stop a shortcut"),
                      Response::RespFunctionNotAllowed);
    }
    ServerJournal &journal = who->getGame()->getJournal();
    if (journal.running) {
        journal.stopRequested = true;
    }
    return Response::RespOk;
}
} // namespace shortcut
