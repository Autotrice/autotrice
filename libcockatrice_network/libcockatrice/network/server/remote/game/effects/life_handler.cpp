// Life totals: GainLife and LoseLife (the plan arm, the Step::Life execute case, and the ResolveUndoStep::Life check
// and undo), plus SetLife, ExchangeLife and ExchangeLifeVariant (LifeHandler, below). A life step changes each affected
// player's life through mutators::changeLife (so life replacements and LifeGained / LifeLost offers apply) and records
// the delta that really landed; undo puts exactly that delta back, offering no LifeLost watchers. SetLife and the
// exchanges land their totals through the same changeLife and record the same Life undo step, so they share this file;
// Poison is not a life total and lives in game_end_handler.cpp.

#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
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
#include <libcockatrice/utility/zone_names.h>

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

namespace
{

const QString kFamily = QStringLiteral("Life");

/// Whether a replacement line's ValidPlayer$ could name @p player, for a line held by @p holder. Anything not plainly
/// "You" or "Opponent" (or no ValidPlayer$ at all) could, so it counts.
bool lineCouldNameLifePlayer(const rules::ScriptAbility &line, const Server_Player *holder, const Server_Player *player)
{
    QString valid = line.param(QStringLiteral("ValidPlayer")).trimmed();
    if (valid.startsWith(QLatin1String("Player."))) {
        valid = valid.mid(7);
    }
    if (valid == QLatin1String("You")) {
        return holder == player;
    }
    if (valid == QLatin1String("Opponent")) {
        return holder != player;
    }
    return true;
}

/// A face-up permanent (or an effect) whose replacement line about life gained (@p gain) or lost could apply to
/// @p player and that the server can't apply: setting or exchanging life is a gain or a loss (CR 119.5, 701.12), so
/// the step is left to the players. Null when nothing like that is in play (or the script library is missing).
const Server_Card *lifeReplacer(const EffectPlanContext &ctx, const Server_Player *player, bool gain)
{
    if (!ctx.library) {
        return nullptr;
    }
    const int events = gain ? rules::ReplacementSpec::LifeGainEvent : rules::ReplacementSpec::LifeLossEvent;
    const auto unreadable = [&](const rules::CardFace &face, const rules::ScriptAbility &line) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        return spec.kind == rules::ReplacementSpec::Unsupported && (spec.events & events);
    };
    for (Server_Player *holder : ctx.players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            const rules::CardFace *face =
                permanent->getFaceDown() ? nullptr : serverrules::faceOf(*ctx.library, permanent);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (unreadable(*face, line) && lineCouldNameLifePlayer(line, holder, player)) {
                    return permanent;
                }
            }
        }
    }
    if (!ctx.players.isEmpty() && ctx.players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(ctx.players.first()->getGame(), *ctx.library)) {
            for (const rules::ScriptAbility &line : source.lines) {
                if (unreadable(*source.face, line) && lineCouldNameLifePlayer(line, source.controller, player)) {
                    return source.card;
                }
            }
        }
    }
    return nullptr;
}

/// The refusal for taking @p player from their life total to @p newTotal, or empty. The same total is no change.
QString lifeChangeRefusal(const EffectPlanContext &ctx, const Server_Player *player, int newTotal)
{
    const int delta = newTotal - player->getLifeTotal();
    if (delta == 0) {
        return {};
    }
    if (const Server_Card *replacer = lifeReplacer(ctx, player, delta > 0)) {
        return QStringLiteral("%1 changes how %2 %3 life; resolve it by hand")
            .arg(nameOf(replacer), player->getPlayerName(),
                 delta > 0 ? QStringLiteral("gains") : QStringLiteral("loses"));
    }
    return {};
}

/// Puts @p p's life total at @p newTotal through mutators::changeLife (so replacements and offers apply), naming
/// @p causeId as ValidCause$, and records the delta that really landed so undo can put exactly that back. SetLife,
/// Redistribute and both halves of ExchangeLife land their totals here.
void landLifeTotal(Server_Game *game,
                   int causeId,
                   Server_Player *p,
                   int newTotal,
                   GameEventStorage &ges,
                   QList<ResolveUndoStep> &undoSteps)
{
    const int before = p->getLifeTotal();
    const Server_Game::LifeLossCauseScope cause(game, causeId);
    mutators::changeLife(p, ges, newTotal - before);
    const int delta = p->getLifeTotal() - before;
    if (delta != 0) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Life;
        step.playerId = p->getPlayerId();
        step.lifeDelta = delta;
        undoSteps.append(step);
    }
}

/// SetLife (and Redistribute$): each player's life total becomes the one planned for them. Undone by the resolver's
/// own life step.
class SetLifeEffect : public PlannedEffect
{
public:
    SetLifeEffect(QList<Server_Player *> _players, QList<int> _totals, Server_Game *_game, int _causeId)
        : players(std::move(_players)), totals(std::move(_totals)), game(_game), causeId(_causeId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            landLifeTotal(game, causeId, players.at(i), totals.at(i), ges, undoSteps);
        }
    }

private:
    QList<Server_Player *> players;
    QList<int> totals;
    Server_Game *game;
    int causeId; ///< ValidCause$: the controller of the spell or ability (-1: none)
};

/// ExchangeLife: the two players swap life totals (CR 701.12). All or nothing: the totals are read when it runs, both
/// locks (a player who can't gain or can't lose life) are tested before anything changes, and equal totals do nothing.
class ExchangeLifeEffect : public PlannedEffect
{
public:
    ExchangeLifeEffect(Server_Player *_first, Server_Player *_second, Server_Game *_game, int _causeId)
        : first(_first), second(_second), game(_game), causeId(_causeId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const int a = first->getLifeTotal();
        const int b = second->getLifeTotal();
        if (a == b || first == second) {
            return;
        }
        auto allowed = [](const Server_Player *p, int delta) {
            return delta > 0 ? serverrules::canGainLife(p) : serverrules::canLoseLife(p);
        };
        if (!allowed(first, b - a) || !allowed(second, a - b)) {
            return; // a lock stops one of them: nothing is exchanged
        }
        landLifeTotal(game, causeId, first, b, ges, undoSteps);
        landLifeTotal(game, causeId, second, a, ges, undoSteps);
    }

private:
    Server_Player *first;
    Server_Player *second;
    Server_Game *game;
    int causeId; ///< ValidCause$: the controller of the spell or ability (-1: none)
};

/// ExchangeLifeVariant: one player's life total and the source permanent's power (or toughness) are exchanged (CR
/// 701.12). The life change is undone by the resolver's own life step; the P/T change by removing its buff.
class ExchangeLifeVariantEffect : public PlannedEffect
{
public:
    ExchangeLifeVariantEffect(Server_Game *_game,
                              Server_Player *_player,
                              Server_Card *_source,
                              const rules::CardScriptLibrary *_library,
                              bool _power,
                              int _plannedStat,
                              const QString &_sourceName,
                              Server_Player *_caster)
        : game(_game), player(_player), source(_source), library(_library), caster(_caster), power(_power),
          plannedStat(_plannedStat), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !player || !source || !player->hasLifeCounter()) {
            return;
        }
        Server_CardZone *zone = source->getZone();
        if (!zone || zone->getName() != ZoneNames::TABLE) {
            return; // the source left: nothing is exchanged
        }
        // The stat and the life total are read again when it runs: an earlier link may have changed either.
        int stat = plannedStat;
        if (library) {
            const Server_Player *controller = qobject_cast<Server_Player *>(zone->getPlayer());
            const rules::CardFacts facts = serverrules::factsOf(*library, source, controller && controller == caster);
            if (facts.powerKnown) {
                stat = power ? facts.power : facts.toughness;
            }
        }
        const int life = player->getLifeTotal();
        const int delta = stat - life;
        if (delta == 0) {
            return;
        }
        if (delta > 0 ? !serverrules::canGainLife(player) : !serverrules::canLoseLife(player)) {
            return; // a lock stops half of the exchange: nothing changes
        }
        ResolveUndoStep lifeStep;
        const Server_Game::LifeLossCauseScope cause(game, caster ? caster->getPlayerId() : -1);
        mutators::changeLife(player, ges, delta, &lifeStep);
        if (lifeStep.lifeDelta == 0) {
            return;
        }
        undoSteps.append(lifeStep);

        EndOfTurnBuff buff;
        buff.targetPlayerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        buff.targetCardId = source->getId();
        buff.sourceName = sourceName;
        buff.setsPT = true;
        buff.setsPower = power;
        buff.setsToughness = !power;
        buff.setPower = power ? life : 0;
        buff.setToughness = power ? 0 : life;
        buff.duration = serverrules::Duration::permanent();
        game->addEotBuffs({buff});
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = buff.targetPlayerId;
        step.cardId = buff.targetCardId;
        step.addedBuffs = {buff};
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    Server_Player *player;
    Server_Card *source;
    const rules::CardScriptLibrary *library;
    Server_Player *caster = nullptr;
    bool power;
    int plannedStat;
    QString sourceName;
};

class LifeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("SetLife"), QStringLiteral("ExchangeLife"), QStringLiteral("ExchangeLifeVariant")};
    }

    bool multipleTargets() const override
    {
        return true; // ExchangeLife takes two target players; plan() refuses the others when they have several
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ExchangeLife")) {
            return planExchange(link, ctx, out);
        }
        if (link.api == QLatin1String("ExchangeLifeVariant")) {
            return planExchangeVariant(link, ctx, out);
        }
        if (link.has(QStringLiteral("Redistribute"))) {
            return planRedistribute(link, ctx, out);
        }
        QList<Server_Player *> affected;
        if (const QString why = effecthandlers::singleTargetPlayers(link, ctx, affected); !why.isEmpty()) {
            return why;
        }
        if (affected.isEmpty()) {
            return {}; // nobody to act on
        }
        int amount = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("LifeAmount"), ctx, &amount)) {
            return QStringLiteral("%1 has an amount the server can't work out; resolve it by hand").arg(link.api);
        }
        for (const Server_Player *p : affected) {
            if (!p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
            }
        }
        const int target = qMax(0, amount);
        for (const Server_Player *p : affected) {
            if (const QString why = lifeChangeRefusal(ctx, p, target); !why.isEmpty()) {
                return why; // nothing has changed yet
            }
        }
        out.effects.append(std::make_shared<SetLifeEffect>(affected, QList<int>(affected.size(), target), ctx.game,
                                                           ctx.caster ? ctx.caster->getPlayerId() : -1));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the P/T exchange has already lapsed or been undone");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }

private:
    /// "Redistribute any number of players' life totals": the caster picks the players, then who gets which total.
    static QString planRedistribute(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        auto refuse = [&](const QString &why) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        };
        if (ctx.targeted || link.has(QStringLiteral("Defined")) || !ctx.ask) {
            return refuse(QStringLiteral("SetLife Redistribute$ needs no targets; resolve it by hand"));
        }
        for (const Server_Player *p : ctx.players) {
            if (!p->hasLifeCounter()) {
                return refuse(QStringLiteral("%1 has no life counter").arg(p->getPlayerName()));
            }
        }
        const QString text = link.param(QStringLiteral("ChoicePrompt")).trimmed();
        PromptSpec pick;
        pick.kind = PromptSpec::PickPlayer;
        pick.min = 0;
        pick.max = ctx.players.size();
        pick.text = text.isEmpty() ? QStringLiteral("Choose any number of players") : text;
        for (const Server_Player *p : ctx.players) {
            pick.options.append({QStringLiteral("p%1").arg(p->getPlayerId()), p->getPlayerName(), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(pick, keys)) {
            return {};
        }
        QList<Server_Player *> chosen;
        for (Server_Player *p : ctx.players) {
            if (keys.contains(QStringLiteral("p%1").arg(p->getPlayerId()))) {
                chosen.append(p);
            }
        }
        if (chosen.size() < 2) {
            return {}; // one total dealt back to one player changes nothing
        }
        // Each chosen player, in turn, names whose total they take; the last one gets the one left.
        QList<Server_Player *> remaining = chosen;
        QList<int> totals;
        for (int i = 0; i < chosen.size(); ++i) {
            Server_Player *from = remaining.first();
            if (remaining.size() > 1) {
                PromptSpec give;
                give.kind = PromptSpec::PickPlayer;
                give.text = QStringLiteral("Whose life total does %1 take?").arg(chosen.at(i)->getPlayerName());
                for (const Server_Player *p : remaining) {
                    give.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                         QStringLiteral("%1 (%2)").arg(p->getPlayerName()).arg(p->getLifeTotal()),
                                         p->getPlayerId()});
                }
                QStringList answer;
                if (!ctx.ask(give, answer)) {
                    return {};
                }
                for (Server_Player *p : remaining) {
                    if (answer.value(0) == QStringLiteral("p%1").arg(p->getPlayerId())) {
                        from = p;
                    }
                }
            }
            remaining.removeAll(from);
            totals.append(from->getLifeTotal());
        }
        for (int i = 0; i < chosen.size(); ++i) {
            if (const QString why = lifeChangeRefusal(ctx, chosen.at(i), totals.at(i)); !why.isEmpty()) {
                return refuse(why);
            }
        }
        out.effects.append(std::make_shared<SetLifeEffect>(chosen, totals, ctx.game,
                                                                    ctx.caster ? ctx.caster->getPlayerId() : -1));
        return {};
    }

    /// You and one target player, or two target players (TargetMin$ 2, TargetMax$ 2).
    static QString planExchange(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.targeted) {
            return QStringLiteral("ExchangeLife has no target player; resolve it by hand");
        }
        const bool pair = link.param(QStringLiteral("TargetMax")).trimmed() == QLatin1String("2");
        if (ctx.targets.size() != (pair ? 2 : 1)) {
            return QStringLiteral("ExchangeLife needs %1 target player(s), not %2; resolve it by hand")
                .arg(pair ? 2 : 1)
                .arg(ctx.targets.size());
        }
        QList<Server_Player *> players;
        if (!pair) {
            players.append(ctx.caster);
        }
        for (const EffectTarget &t : ctx.targets) {
            if (!t.player || t.card) {
                return QStringLiteral("ExchangeLife needs a player target, not a card");
            }
            players.append(t.player);
        }
        if (players.size() != 2 || !players[0] || !players[1]) {
            return QStringLiteral("ExchangeLife can't name both players; resolve it by hand");
        }
        for (const Server_Player *p : players) {
            if (!p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
            }
        }
        // Both halves are tested before anything changes: one replaceable half leaves the whole exchange to the
        // players.
        const int a = players[0]->getLifeTotal();
        const int b = players[1]->getLifeTotal();
        if (a != b && players[0] != players[1]) {
            if (const QString why = lifeChangeRefusal(ctx, players[0], b); !why.isEmpty()) {
                return why;
            }
            if (const QString why = lifeChangeRefusal(ctx, players[1], a); !why.isEmpty()) {
                return why;
            }
        }
        // REMEMBER-LIFE: the numbers the following links read as `Count$RememberedNumber`. The exchange is planned
        // from the totals it reads now, so both are known before it runs; a locked half leaves the resolve by hand.
        if (ctx.remembered) {
            if (link.param(QStringLiteral("RememberDifference")).trimmed() == QLatin1String("True")) {
                ctx.remembered->amount = qAbs(a - b);
                ctx.remembered->produced = true;
            } else if (link.param(QStringLiteral("RememberOwnLoss")).trimmed() == QLatin1String("True")) {
                // How much the caster loses: its life before the exchange minus the total it takes over. A caster
                // in neither half loses nothing (Forge remembers 0), rather than the first player's loss.
                int ownLoss = 0;
                if (players[0] == ctx.caster) {
                    ownLoss = a - b;
                } else if (players[1] == ctx.caster) {
                    ownLoss = b - a;
                }
                ctx.remembered->amount = qMax(0, ownLoss);
                ctx.remembered->produced = true;
            }
        }
        out.effects.append(std::make_shared<ExchangeLifeEffect>(players[0], players[1], ctx.game,
                                                                ctx.caster ? ctx.caster->getPlayerId() : -1));
        return {};
    }

    /// ExchangeLifeVariant: one player and the source permanent exchange the player's life total with the
    /// permanent's power (Mode$ Power) or toughness (Mode$ Toughness).
    static QString planExchangeVariant(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        auto refuse = [&](const QString &why) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        };
        const QString mode = link.param(QStringLiteral("Mode")).trimmed();
        const bool power = mode == QLatin1String("Power");
        if (!power && mode != QLatin1String("Toughness")) {
            return refuse(
                QStringLiteral("%1 is not a stat the server exchanges with life; resolve it by hand").arg(mode));
        }
        Server_Player *player = nullptr;
        if (ctx.targeted) {
            if (ctx.targets.size() != 1 || !ctx.targetPlayer) {
                return refuse(QStringLiteral("ExchangeLifeVariant needs one player target; resolve it by hand"));
            }
            player = ctx.targetPlayer;
        } else {
            if (!ctx.definedPlayers) {
                return refuse(QStringLiteral("the player is not known; resolve it by hand"));
            }
            const QList<Server_Player *> defined = ctx.definedPlayers(QStringLiteral("You"));
            if (defined.size() != 1 || !defined.first()) {
                return refuse(QStringLiteral("ExchangeLifeVariant needs exactly one player; resolve it by hand"));
            }
            player = defined.first();
        }
        Server_Card *source = ctx.sourcePermanent;
        if (!source || !source->getZone() || source->getZone()->getName() != ZoneNames::TABLE) {
            return refuse(QStringLiteral("the source left the battlefield; nothing is exchanged"));
        }
        if (!ctx.library) {
            return refuse(QStringLiteral("the %1 of %2 is not known; resolve it by hand")
                              .arg(power ? QStringLiteral("power") : QStringLiteral("toughness"), nameOf(source)));
        }
        Server_Player *controller = qobject_cast<Server_Player *>(source->getZone()->getPlayer());
        rules::CardFacts facts = serverrules::factsOf(*ctx.library, source, controller && controller == ctx.caster);
        int basePower = 0;
        int baseToughness = 0;
        if (!facts.powerKnown && source->getPT().isEmpty() &&
            serverrules::basePtOf(*ctx.library, source, basePower, baseToughness)) {
            facts.powerKnown = true; // no displayed P/T yet: the script's
            facts.power = basePower;
            facts.toughness = baseToughness;
        }
        if (!facts.powerKnown) {
            return refuse(QStringLiteral("the %1 of %2 is not known; resolve it by hand")
                              .arg(power ? QStringLiteral("power") : QStringLiteral("toughness"), nameOf(source)));
        }
        const int stat = power ? facts.power : facts.toughness;
        if (!player->hasLifeCounter()) {
            return refuse(QStringLiteral("%1 has no life counter").arg(player->getPlayerName()));
        }
        if (const QString why = lifeChangeRefusal(ctx, player, stat); !why.isEmpty()) {
            return refuse(why);
        }
        if (stat == player->getLifeTotal()) {
            out.counts = false; // the exchange would change nothing
            return {};
        }
        const QString sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<ExchangeLifeVariantEffect>(ctx.game, player, source, ctx.library, power,
                                                                       stat, sourceName, ctx.caster));
        return {};
    }
};

} // namespace

QString effecthandlers::singleTargetPlayers(const rules::ScriptAbility &link,
                                            const EffectPlanContext &ctx,
                                            QList<Server_Player *> &affected)
{
    if (ctx.targets.size() > 1) {
        return QStringLiteral("%1 takes one target here, but this spell has %2 arrows; resolve it by hand")
            .arg(link.api)
            .arg(ctx.targets.size());
    }
    if (ctx.targeted) {
        if (!ctx.targetPlayer) {
            return QStringLiteral("%1 needs a player target, not a card").arg(link.api);
        }
        affected.append(ctx.targetPlayer);
    } else if (ctx.definedPlayers) {
        QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        if (defined == QLatin1String("ParentTarget") && rules::playerDefinedApis().contains(link.api)) {
            defined = QStringLiteral("Targeted"); // H10a: the lone targeting parent is the chain's target
        }
        affected = ctx.definedPlayers(defined);
    }
    return {};
}

std::shared_ptr<const EffectHandler> effecthandlers::makeLifeHandler()
{
    return std::make_shared<LifeHandler>();
}
