// Mill: the resolve side of Step::Mill (top cards of a library to the graveyard, or where a redirect sends them) and
// the check and undo of the ResolveUndoStep::Mill and MillExile it records. The support side is in libcockatrice/rules.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../resolve_pause.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "resolve_arms.h"

#include <QMap>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace resolvearms
{

/// Where a Mill or MillExile step's cards are.
QString milledZone(const ResolveUndoStep &step)
{
    if (step.kind != ResolveUndoStep::MillExile) {
        return QString::fromLatin1(ZoneNames::GRAVE);
    }
    // A redirect: exile unless the step names the hand or the library.
    return step.data.value(QStringLiteral("zone"), QString::fromLatin1(ZoneNames::EXILE)).toString();
}

/// Where the milled card @p id sits in @p holder, as a move addresses it: its id, or its position in a library; -1
/// gone.
int milledCardRef(const Server_CardZone *holder, int id)
{
    for (int i = 0; i < int(holder->getCards().size()); ++i) {
        if (holder->getCards().at(i)->getId() == id) {
            return holder->getName() == QLatin1String(ZoneNames::DECK) ? i : id;
        }
    }
    return -1;
}

void executeMillStep(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const QList<Server_Player *> &players,
                     const Step &step,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &record,
                     QList<Event_GameLogNotice> &notices,
                     QHash<const Server_Card *, resolvepause::SavedCardRef> &stepRemaps,
                     const RedirectNoticeFn &redirectNotice)
{
    Q_UNUSED(game);
    for (Server_Player *p : step.players) {
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
        if (!deck || !grave) {
            continue;
        }
        const int n = qMin(step.amount, static_cast<int>(deck->getCards().size()));
        ResolveUndoStep undoStep;
        undoStep.playerId = p->getPlayerId();
        // by redirector and the zone it sends to
        QMap<std::pair<const Server_Card *, QString>, QList<ResolveSnapshotCard>> redirected;
        bool shuffleLibrary = false;
        for (int i = 0; i < n; ++i) {
            Server_Card *milled = deck->getCards().at(0);
            // Judged against the board as it is now, card by card.
            const effectsupport::MoveVerdict verdict =
                effectsupport::automatedMove(library, players, milled, p, p, QStringLiteral("Library"),
                                             QStringLiteral("Graveyard"))
                    .verdict;
            // A blocker that turned up since planning, or a library-top redirect: to the graveyard.
            const bool toLibrary = verdict.zone == QLatin1String(ZoneNames::DECK);
            Server_CardZone *to = nullptr;
            if (!verdict.blocker && verdict.redirector &&
                (!toLibrary || verdict.libraryPosition == -1 || verdict.shuffle)) {
                to = p->getZones().value(verdict.zone);
            }
            const bool isRedirected = to != nullptr;
            shuffleLibrary = shuffleLibrary || (isRedirected && verdict.shuffle);
            CardToMove top;
            top.set_card_id(0); // the library is addressed by position, not card id
            if (mutators::moveCard(p, ges, deck, {&top}, isRedirected ? to : grave,
                                   isRedirected && toLibrary && !verdict.shuffle ? -1 : 0, 0) != Response::RespOk) {
                break; // record only the cards that actually moved
            }
            stepRemaps.insert(milled,
                              {p->getPlayerId(), isRedirected ? verdict.zone : QString::fromLatin1(ZoneNames::GRAVE),
                               milled->getId()});
            // One undo step per run of cards with the same destination, so undoing them in reverse
            // order rebuilds the library as it was.
            const ResolveUndoStep::Kind kind = isRedirected ? ResolveUndoStep::MillExile : ResolveUndoStep::Mill;
            const QString zoneName = isRedirected ? verdict.zone : QString();
            if ((undoStep.kind != kind || undoStep.data.value(QStringLiteral("zone")).toString() != zoneName) &&
                !undoStep.milledCardIds.isEmpty()) {
                record.append(undoStep);
                undoStep.milledCardIds.clear();
                undoStep.data.clear();
            }
            undoStep.kind = kind;
            if (isRedirected) {
                undoStep.data.insert(QStringLiteral("zone"), zoneName);
            }
            undoStep.milledCardIds.append(milled->getId());
            if (isRedirected) {
                ResolveSnapshotCard named;
                named.name = nameOf(milled);
                redirected[{verdict.redirector, zoneName}].append(named);
            }
        }
        if (!undoStep.milledCardIds.isEmpty()) {
            record.append(undoStep);
        }
        if (shuffleLibrary) {
            // The Shuffle handler keeps the order from before the shuffle, so the mill undo can put the
            // milled cards back on top of it afterwards.
            Server_CardZone *millDeck = p->getZones().value(ZoneNames::DECK);
            QVariantList order;
            for (const Server_Card *card : millDeck ? millDeck->getCards() : QList<Server_Card *>()) {
                order.append(card->getId());
            }
            Command_Shuffle shuffleCmd;
            shuffleCmd.set_zone_name(ZoneNames::DECK);
            ResponseContainer shuffleRc(0);
            p->cmdShuffle(shuffleCmd, shuffleRc, ges);
            ResolveUndoStep shuffleStep;
            shuffleStep.kind = ResolveUndoStep::Handler;
            shuffleStep.handler = QStringLiteral("Shuffle");
            shuffleStep.playerId = p->getPlayerId();
            shuffleStep.data.insert(QStringLiteral("order"), order);
            record.append(shuffleStep);
        }
        for (auto it = redirected.cbegin(); it != redirected.cend(); ++it) {
            Event_GameLogNotice notice = redirectNotice(it.key().first, it.key().second, it.value());
            if (it.key().second != QLatin1String(ZoneNames::EXILE)) {
                notice.clear_reason(); // cards that went from library to hand or library stay unnamed
            }
            notices.append(notice);
        }
    }
}

QString checkMillUndo(Server_Game *game, const ResolveUndoStep &step)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    if (!p) {
        return QStringLiteral("an affected player is no longer in the game");
    }
    Server_CardZone *holder = p->getZones().value(milledZone(step));
    if (!holder || !p->getZones().value(ZoneNames::DECK)) {
        return QStringLiteral("%1's zones are unavailable").arg(p->getPlayerName());
    }
    for (int cardId : step.milledCardIds) {
        if (milledCardRef(holder, cardId) < 0) {
            const QString zoneName = milledZone(step);
            return QStringLiteral("a card milled from %1's library is no longer in their %2")
                .arg(p->getPlayerName(), zoneName == QLatin1String(ZoneNames::EXILE)  ? QStringLiteral("exile")
                                         : zoneName == QLatin1String(ZoneNames::HAND) ? QStringLiteral("hand")
                                         : zoneName == QLatin1String(ZoneNames::DECK) ? QStringLiteral("library")
                                                                                      : QStringLiteral("graveyard"));
        }
    }
    return {};
}

void undoMillStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    Server_CardZone *holder = p->getZones().value(milledZone(step));
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    // Last milled goes back first, so the first milled card ends up on top again.
    for (int k = step.milledCardIds.size() - 1; k >= 0; --k) {
        CardToMove ret;
        ret.set_card_id(milledCardRef(holder, step.milledCardIds.at(k)));
        mutators::moveCard(p, ges, holder, {&ret}, deck, 0, 0, false);
    }
}

} // namespace resolvearms
