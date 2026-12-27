// GainLife and LoseLife: the plan arm, the Step::Life execute case, and the ResolveUndoStep::Life check and undo.
// A life step changes each affected player's life through mutators::changeLife (so life replacements and LifeGained /
// LifeLost offers apply) and records the delta that really landed; undo puts exactly that delta back, offering no
// LifeLost watchers.

#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_life_statics.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "earlier_targets.h"
#include "entering_amount.h"
#include "guarded_effect.h"
#include "life_replace.h"
#include "resolve_arms.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace resolvearms
{

QString planLifeArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QString &api,
                    const QString &defined,
                    bool targeted,
                    const QList<rules::ScriptAbility> &supportedLinks,
                    int linkIndex,
                    ArmOutcome &outcome)
{
    Server_Game *game = arm.handlerContext.game;
    Server_Card *card = arm.card;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    RememberedCards &remembered = arm.remembered;
    QList<Step> &steps = arm.steps;
    int &supportedEffects = arm.supportedEffects;
    outcome = ArmOutcome::Return;
    QList<Server_Player *> affected;
    if (targeted) {
        if (const QString why = definedresolver::affectedPlayers(link, handlerContext, affected); !why.isEmpty()) {
            return why;
        }
    }
    if (!targeted && api == QLatin1String("GainLife") && defined == QLatin1String("RememberedController")) {
        // S4c2: each player who owns a card the earlier Draw remembered gains the life, once. The drawn
        // cards are still in their owner's library while the chain is planned, so the zone names the owner.
        if (!remembered.produced) {
            const QString why = QStringLiteral("this gains life by what was remembered, which the server "
                                               "doesn't have; resolve it by hand");
            gaplog::recordGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        }
        for (const Server_Card *rc : remembered.cards) {
            Server_Player *owner =
                (rc && rc->getZone()) ? qobject_cast<Server_Player *>(rc->getZone()->getPlayer()) : nullptr;
            if (owner && !affected.contains(owner)) {
                affected.append(owner);
            }
        }
    } else if (!targeted && !earliertargets::names(defined)) {
        if (const QString why = definedresolver::affectedPlayers(link, handlerContext, affected); !why.isEmpty()) {
            return why;
        }
    } else if (!targeted) {
        if (const QString why = earliertargets::players(handlerContext, affected); !why.isEmpty()) {
            return why;
        }
    }
    // RememberTargets$ / ForgetOtherTargets$ (the pair Destroy reads): the targeted players stay on the
    // source, where a later resolve (a leaves trigger) reads them as `Defined$ Remembered`.
    const bool rememberTargets = link.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
    if (link.param(QStringLiteral("ForgetOtherTargets")).trimmed() == QLatin1String("True")) {
        remembered.cards.clear();
        remembered.lkiFacts.clear();
        remembered.amount.reset();
        remembered.pendingTokenGroups.clear();
        remembered.players.clear();
        remembered.produced = true;
        remembered.playersProduced = true;
    }
    if (rememberTargets) {
        for (Server_Player *each : affected) {
            if (!remembered.players.contains(each)) {
                remembered.players.append(each);
            }
        }
        remembered.playersProduced = true;
        remembered.produced = remembered.produced || !affected.isEmpty();
    }
    if (const QString reason =
            effectsupport::replacementRefusal(handlerContext,
                                              api == QLatin1String("GainLife") ? rules::ReplacementSpec::LifeGainEvent
                                                                               : rules::ReplacementSpec::LifeLossEvent,
                                              api);
        !reason.isEmpty()) {
        return reason;
    }
    const int sign = api == QLatin1String("GainLife") ? 1 : -1;
    // "You gain life equal to the damage dealt this way": a spell's own `Count$TotalDamageDoneByThisTurn`
    // after a damage link is the damage that link has dealt by the time this step runs (zero while planning).
    bool readsOwnDamage = false;
    if (!card->isOfferedTrigger() && handlerContext.svars &&
        handlerContext.svars->value(link.param(QStringLiteral("LifeAmount")).trimmed()).trimmed() ==
            QLatin1String("Count$TotalDamageDoneByThisTurn")) {
        for (int earlier = 0; earlier < linkIndex; ++earlier) {
            const QString &earlierApi = supportedLinks.at(earlier).api;
            readsOwnDamage =
                readsOwnDamage || earlierApi == QLatin1String("DealDamage") || earlierApi == QLatin1String("DamageAll");
        }
    }
    int amount = 0;
    // `Count$AFLifeLost`: the life the chain's earlier LoseLife link took (Extort's gain), recorded when that
    // link was planned. With no such link the amount stays manual.
    bool readsLifeLost = false;
    if (handlerContext.svars &&
        handlerContext.svars->value(link.param(QStringLiteral("LifeAmount")).trimmed()).trimmed() ==
            QLatin1String("Count$AFLifeLost")) {
        if (!remembered.lifeLost) {
            return QStringLiteral("this gains the life an earlier link took, which wasn't planned; resolve it "
                                  "by hand");
        }
        amount = *remembered.lifeLost;
        readsLifeLost = true;
    }
    // A spell's own damage tally is read when the step runs, not now (no source key on the stack).
    if (!readsLifeLost && !readsOwnDamage &&
        !effectsupport::amountOf(link, QStringLiteral("LifeAmount"), handlerContext, &amount, QStringLiteral("1"))) {
        return QStringLiteral("this spell has no life amount the server can work out; resolve it by hand");
    }
    amount = qMax(0, amount);
    for (const Server_Player *p : affected) {
        if (!p->hasLifeCounter()) {
            return QStringLiteral("%1 has no life counter").arg(QString::fromStdString(p->getUserInfo()->name()));
        }
    }
    if (sign < 0 && !readsOwnDamage) {
        // `Count$AFLifeLost`: the life this link takes, for a later link of the chain (Extort's gain). A
        // player a lock stops from losing life lost none.
        // The loss goes through the same life-loss replacements as mutators::changeLife (doubling,
        // prevention), so the gain reads what each player really loses.
        const rules::CardScriptLibrary *lossLibrary = game && game->getRoom() && game->getRoom()->getServer()
                                                          ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                          : nullptr;
        QList<Server_Player *> everyone;
        if (lossLibrary && game->getAutomateCardEffects()) {
            for (Server_AbstractPlayer *other : game->getPlayers()) {
                if (auto *real = qobject_cast<Server_Player *>(other)) {
                    everyone.append(real);
                }
            }
        }
        int taken = 0;
        for (const Server_Player *p : affected) {
            if (!serverrules::canLoseLife(p)) {
                continue;
            }
            const Server_Card *unreadable = nullptr;
            taken += lossLibrary && game->getAutomateCardEffects() && amount > 0
                         ? effectsupport::replacedLifeLoss(*lossLibrary, everyone, amount, p, false, &unreadable)
                         : amount;
        }
        remembered.lifeLost = taken;
    }
    steps.append({Step::Life, affected, sign * amount});
    steps.last().amountIsDamageDealt = readsOwnDamage ? sign : 0;
    steps.last().lateAmount = guardedeffect::afterEnteringReader(supportedLinks, linkIndex,
                                                                 QStringLiteral("LifeAmount"), sign, handlerContext);
    steps.last().guardLabel = QStringLiteral("the %1 step").arg(api);
    ++supportedEffects;
    outcome = ArmOutcome::Continue;
    return {};
}

void executeLifeStep(Server_Game *game,
                     const Step &step,
                     Server_Player *caster,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &recordSteps,
                     const std::function<void(const Step &, Server_Player *, int)> &noteDamage)
{
    for (Server_Player *p : step.players) {
        const int before = p->getLifeTotal();
        // S5c: a damage step is damage, so `IsDamage$ True` life-loss replacements (Worship) apply.
        // ValidCause$: a LoseLife step (not damage) names the controller of the spell or ability.
        {
            // A gain names its cause too: Rain of Gore replaces what a spell or ability causes.
            const Server_Game::LifeLossCauseScope cause(
                game, !step.dealsDamage && !step.noLossCause && caster ? caster->getPlayerId() : -1);
            mutators::changeLife(p, ges, step.amount, nullptr, step.dealsDamage);
        }
        const int delta = p->getLifeTotal() - before;
        if (step.amount < 0 && step.dealsDamage) {
            // damage is dealt even to a player whose life total can't change
            noteDamage(step, p, delta < 0 ? -delta : -step.amount);
        }
        if (delta != 0) {
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::Life;
            undoStep.playerId = p->getPlayerId();
            undoStep.lifeDelta = delta;
            recordSteps.append(undoStep);
        }
    }
}

QString checkLifeUndo(Server_Game *game, const ResolveUndoStep &step)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    if (!p) {
        return QStringLiteral("an affected player is no longer in the game");
    }
    if (!p->hasLifeCounter()) {
        return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
    }
    return {};
}

void undoLifeStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    p->changeLife(-step.lifeDelta, ges, false, true);
}

} // namespace resolvearms
