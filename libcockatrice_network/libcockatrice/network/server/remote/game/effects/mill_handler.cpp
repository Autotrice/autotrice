// Mill: the plan of a Mill link, the resolve side of stepkind::Mill (top cards of a library to the graveyard, or where
// a redirect sends them) and the check and undo of the ResolveUndoStep::Mill and MillExile it records. The support side
// is in libcockatrice/rules.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_move_verdict.h"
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
#include <libcockatrice/rules/link_specs/mill_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace resolvearms
{

QString planMillArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QList<rules::ScriptAbility> &supportedLinks,
                    int linkIndex,
                    const MillDeps &deps)
{
    const rules::MillLinkSpec linkSpec{link};
    const rules::CardScriptLibrary &library = arm.library;
    const QList<Server_Player *> &players = arm.players;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    RememberedCards &remembered = arm.remembered;
    QList<Step> &steps = arm.steps;
    QList<Server_Player *> milling;
    if (const QString why = definedresolver::affectedPlayers(link, handlerContext, milling); !why.isEmpty()) {
        return why;
    }
    int amount = 0;
    if (!effectsupport::amountOf(link, QStringLiteral("NumCards"), handlerContext, &amount) || amount < 0) {
        return QStringLiteral("this spell has no mill amount the server can read");
    }
    const bool rememberMilled = linkSpec.rememberMilled().trimmed() == QLatin1String("True");
    // CHOSEN-STATE: Imprint$ True keeps the milled cards on the source permanent, where a later link reads
    // them as Defined$ Imprinted. Only a permanent on the battlefield can hold them.
    const bool imprint = linkSpec.imprint().trimmed() == QLatin1String("True");
    if (imprint && (!sourcePermanent || !sourcePermanent->getZone() ||
                    sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
        return QStringLiteral("the source of the imprint is not on the battlefield; resolve it by hand");
    }
    if (rememberMilled && !deps.handChangedBy.isEmpty()) {
        return QStringLiteral("remembering the milled cards depends on what %1 did first "
                              "(prompt:after-%1); resolve it by hand")
            .arg(deps.handChangedBy);
    }
    bool fetchesFromGraveyardLater = false; // a later link takes cards out of a graveyard to somewhere not exile
    for (auto later = linkIndex + 1; later < supportedLinks.size(); ++later) {
        const rules::ScriptAbility &next = supportedLinks.at(later);
        fetchesFromGraveyardLater =
            fetchesFromGraveyardLater || (rules::MillLinkSpec(next).origin().contains(QLatin1String("Graveyard")) &&
                                          rules::MillLinkSpec(next).destination().trimmed() != QLatin1String("Exile"));
    }
    QList<Server_Card *> imprintCards; // CHOSEN-STATE: the milled cards Imprint$ True keeps on the source
    for (Server_Player *p : milling) {
        // The cards a Mill takes are the library's top ones as the plan sees it; one Mill link after another
        // continues below the cards the earlier ones take.
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        const int already = deps.milledSoFar.value(p);
        const int size = deck ? int(deck->getCards().size()) : 0;
        // MILL-REPLACE: Bruvac the Grandiloquent and The Water Crystal change how many cards an opponent
        // mills. A line the server can't apply leaves the mill to the player.
        const Server_Card *millReplacer = nullptr;
        const int millAmount = effectsupport::replacedMillCount(library, players, p, amount, &millReplacer);
        if (millReplacer) {
            return QStringLiteral("%1 changes how many cards %2 mills; resolve it by hand")
                .arg(nameOf(millReplacer), p->getPlayerName());
        }
        const int taken = qMax(0, qMin(millAmount, size - already));
        // A redirect to exile, hand or the library's bottom is applied when the step runs; a replacer the
        // server can't apply, or a redirect to the library's top (the card would still be there to be taken by
        // the next link), leaves the mill to the player.
        for (int i = 0; i < taken; ++i) {
            Server_Card *top = deck->getCards().at(already + i);
            const effectsupport::AutomatedMoveResult millMove = effectsupport::automatedMove(
                library, players, top, p, p, QStringLiteral("Library"), QStringLiteral("Graveyard"));
            const effectsupport::MoveVerdict &verdict = millMove.verdict;
            const bool toTop = verdict.zone == QLatin1String(ZoneNames::DECK) && verdict.libraryPosition != -1;
            if (const Server_Card *replacer = verdict.blocker ? verdict.blocker
                                              : toTop         ? verdict.redirector
                                                              : nullptr) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
            const bool toExile = verdict.zone == QLatin1String(ZoneNames::EXILE);
            if (verdict.zone == QLatin1String(ZoneNames::HAND)) {
                // The planned hand doesn't hold this card yet, so later hand picks can't be asked.
                deps.milledToHand(p);
            }
            // CR 701.17c: a milled card is still found in a public zone, not in a hand or library.
            const bool countsAsMilled = !verdict.redirector || toExile;
            if (imprint && countsAsMilled) {
                imprintCards.append(top);
            }
            if (!rememberMilled) {
                continue;
            }
            if (toExile && fetchesFromGraveyardLater) {
                // CR 701.17c: the later link could find the card in exile, but only looks in the graveyard.
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(verdict.redirector));
            }
            if (countsAsMilled) {
                remembered.cards.append(top);
            }
        }
        deps.milledSoFar[p] = already + taken;
        // One step per player: a replacement may mill a different number from the same event.
        steps.append({stepkind::Mill, {p}, millAmount});
    }
    if (rememberMilled) {
        remembered.produced = true;
    }
    if (imprint && !imprintCards.isEmpty()) {
        // The later links of this plan read the cards now; the source keeps them once the plan runs.
        remembered.imprinted.append(imprintCards);
    }
    if (imprint && !imprintCards.isEmpty()) {
        Step imprintStep{stepkind::Handler, {}, 0};
        imprintStep.effect = effecthandlers::makeImprintEffect(sourcePermanent, imprintCards, true);
        steps.append(imprintStep);
    }
    ++arm.supportedEffects;
    return {};
}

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
            ResolveUndoStep shuffleStep = effecthandlers::handlerStep(QStringLiteral("Shuffle"), p->getPlayerId(), -1);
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

namespace resolvearms
{
namespace
{

class MillArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("MillArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Mill")};
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &) const override
    {
        ArmLink &at = *ctx.arm;
        const QString reason = planMillArm(at.context, link, at.supportedLinks, at.linkIndex, at.mill);
        at.returns = !reason.isEmpty();
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makeMillArmHandler()
{
    return std::make_shared<MillArmHandler>();
}

} // namespace resolvearms
