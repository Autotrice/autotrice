// AddPhase (API-ADD-PHASE): the resolve side. The support side is libcockatrice/rules/effects/add_phase.cpp.
//
// Queues an extra phase (EXTRA-PHASES: Server_Game::extraPhaseQueue / takeExtraPhaseRedirect) to be inserted the
// next time the game leaves `AfterPhase$` forward (default: the phase this resolves in), `NumPhases$` times in a
// row, resuming at `FollowedBy$` (default: wherever the game would otherwise have gone) once they are all used.
// `ConditionPlayerTurn$ True`/`False` is a resolve-time gate (the ability does nothing when it fails, like any
// other condition), not an ongoing scope: the queue itself is cleared with the rest of this turn's phase
// bookkeeping at the next turn change, so an insertion never reaches into a later turn. Undo removes the queued
// entry, and is refused once it has redirected at least once (CR 500.something's "already happened" principle,
// mirrored from AddTurn/SkipTurn).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/add_phase.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

const QString kFamily = QStringLiteral("AddPhase");
/// More copies than this in one resolve is refused: nobody means a hundred extra phases.
constexpr int kMaxPhases = 20;

/// `ExtraPhaseDelayedTrigger$` (`Static$ True`): runs the Execute chain without the stack as the extra combat begins.
/// The source card is held as an object and only used if it is still in a zone. A link that can't be planned stops the
/// chain and the players do the rest by hand.
void runDelayedExecute(Server_Game *game,
                       const rules::CardScriptLibrary *library,
                       int controllerId,
                       const Server_Card *sourceObject,
                       const QMap<QString, QString> &svars,
                       QString next)
{
    auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(controllerId, nullptr));
    Server_Card *source = serverrules::findCardByObject(game, sourceObject);
    if (!controller || controller->getConceded() || !source) {
        return;
    }
    GameEventStorage ges;
    while (!next.isEmpty()) {
        const rules::ScriptAbility link = rules::ScriptAbility::parse(svars.value(next));
        const auto handler = EffectHandlerRegistry::instance().find(link.api);
        if (!handler) {
            break;
        }
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = controller;
        ctx.library = library;
        ctx.sourcePermanent = source;
        ctx.svars = &svars;
        ctx.players = serverrules::livePlayers(game);
        ctx.definedPlayers = [controller](const QString &) { return QList<Server_Player *>{controller}; };
        EffectPlan plan;
        if (!handler->plan(link, ctx, plan).isEmpty()) {
            break;
        }
        QList<ResolveUndoStep> undoSteps; // not kept: AddPhase refuses undo once its phase has started
        for (const auto &effect : plan.effects) {
            effect->execute(ges, undoSteps);
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    ges.sendToGame(game);
}

/// `ConditionPhases$` is a comma list of phase names; `Main` stands for both main phases.
bool parseConditionPhases(const QString &list, QList<int> *out)
{
    QList<int> phases;
    for (const QString &raw : list.split(QLatin1Char(','))) {
        const QString name = raw.trimmed();
        if (name == QLatin1String("Main")) {
            phases << 3 << 9;
            continue;
        }
        int number = -1;
        if (!rules::addphase::phaseNumber(name, &number)) {
            return false;
        }
        phases.append(number);
    }
    if (out) {
        *out = phases;
    }
    return true;
}

/// The phase `AfterPhase$` @p name means from @p currentPhase: plain `Main` is the main phase the effect resolves in,
/// not always the first one.
int afterPhaseNumber(const QString &name, int currentPhase)
{
    if (name.trimmed() == QLatin1String("Main") && (currentPhase == 3 || currentPhase == 9)) {
        return currentPhase;
    }
    int phase = -1;
    return rules::addphase::phaseNumber(name, &phase) ? phase : -1;
}

class AddPhaseEffect : public PlannedEffect
{
public:
    AddPhaseEffect(Server_Game *_game,
                   int _afterPhase,
                   int _startPhase,
                   int _exitPhase,
                   int _followedByPhase,
                   int _count,
                   std::function<void()> _onStart)
        : game(_game), afterPhase(_afterPhase), startPhase(_startPhase), exitPhase(_exitPhase),
          followedByPhase(_followedByPhase), count(_count), onStart(std::move(_onStart))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const int id = game->addExtraPhase(afterPhase, startPhase, exitPhase, followedByPhase, count, onStart);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.data.insert(QStringLiteral("id"), id);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    int afterPhase;
    int startPhase;
    int exitPhase;
    int followedByPhase;
    int count;
    std::function<void()> onStart;
};

class AddPhaseHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AddPhase")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.has(QStringLiteral("ConditionPlayerTurn"))) {
            const bool wantsOwnTurn =
                link.param(QStringLiteral("ConditionPlayerTurn")).trimmed() == QLatin1String("True");
            const bool isOwnTurn = ctx.caster && ctx.game->getActivePlayer() == ctx.caster->getPlayerId();
            if (wantsOwnTurn != isOwnTurn) {
                return {}; // the condition failed: this link does nothing, like any other Condition*.
            }
        }
        if (link.has(QStringLiteral("ConditionPhases"))) {
            QList<int> phases;
            if (!parseConditionPhases(link.param(QStringLiteral("ConditionPhases")), &phases)) {
                return QStringLiteral("%1 has a ConditionPhases$ the server does not know; resolve it by hand")
                    .arg(link.api);
            }
            if (!phases.contains(ctx.game->getActivePhase())) {
                return {}; // the condition failed: this link does nothing and the rest of the chain runs.
            }
        }
        // BeforeFirstPostCombatMainEnd$ True: past the second main phase (end step) it is too late to add the phase
        // after it, so the link does nothing.
        if (link.param(QStringLiteral("BeforeFirstPostCombatMainEnd")).trimmed() == QLatin1String("True") &&
            ctx.game->getActivePhase() > 9) {
            return {};
        }
        int startPhase = -1;
        if (!rules::addphase::phaseNumber(link.param(QStringLiteral("ExtraPhase")), &startPhase)) {
            return QStringLiteral("%1 has no ExtraPhase$ the server knows; resolve it by hand").arg(link.api);
        }
        const QString extraPhaseName = link.param(QStringLiteral("ExtraPhase"));
        const int exitPhase = rules::addphase::extraPhaseExit(extraPhaseName, startPhase);
        int afterPhase = ctx.game->getActivePhase();
        if (link.has(QStringLiteral("AfterPhase"))) {
            afterPhase = afterPhaseNumber(link.param(QStringLiteral("AfterPhase")), ctx.game->getActivePhase());
            if (afterPhase == -1) {
                return QStringLiteral("%1 has no AfterPhase$ the server knows; resolve it by hand").arg(link.api);
            }
        }
        int followedByPhase = -1;
        if (link.has(QStringLiteral("FollowedBy")) &&
            !rules::addphase::phaseNumber(link.param(QStringLiteral("FollowedBy")), &followedByPhase)) {
            return QStringLiteral("%1 has no FollowedBy$ the server knows; resolve it by hand").arg(link.api);
        }
        int count = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("NumPhases"), ctx, &count, QStringLiteral("1"))) {
            return QStringLiteral("%1 has a number of phases the server can't work out; resolve it by hand")
                .arg(link.api);
        }
        if (count > kMaxPhases) {
            return QStringLiteral("%1 names %2 extra phases; do it by hand").arg(link.api).arg(count);
        }
        if (count <= 0) {
            return {};
        }
        if (ctx.library) {
            const QString sourceName =
                ctx.spell ? effecthandlers::nameOf(ctx.spell) : effecthandlers::nameOf(ctx.sourcePermanent);
            if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                    ctx.game, *ctx.library, ctx.players, rules::ReplacementSpec::BeginPhaseEvent, nullptr, {}, {},
                    false, false, sourceName, link.api, QStringLiteral("resolve"));
                !gate.allowed()) {
                return gate.reason;
            }
        }
        std::function<void()> onStart;
        if (link.has(QStringLiteral("ExtraPhaseDelayedTrigger"))) {
            const rules::CardFace *spellFace = ctx.spell ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
            const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
            const Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
            if (!svars || !source || !ctx.caster || !rules::checkAbilityLink(link, false, svars).isEmpty()) {
                return QStringLiteral("%1 has a delayed trigger the server can't run; resolve it by hand")
                    .arg(link.api);
            }
            const rules::ScriptAbility trigger = rules::ScriptAbility::parse(
                svars->value(link.param(QStringLiteral("ExtraPhaseDelayedTrigger")).trimmed()));
            const bool ownCombatOnly = trigger.param(QStringLiteral("ValidPlayer")).trimmed() == QLatin1String("You");
            onStart = [game = ctx.game, library = ctx.library, controllerId = ctx.caster->getPlayerId(), source,
                       vars = *svars, next = link.param(QStringLiteral("ExtraPhaseDelayedTriggerExecute")).trimmed(),
                       ownCombatOnly] {
                if (ownCombatOnly && game->getActivePlayer() != controllerId) {
                    return;
                }
                runDelayedExecute(game, library, controllerId, source, vars, next);
            };
        }
        out.effects.append(std::make_shared<AddPhaseEffect>(ctx.game, afterPhase, startPhase, exitPhase,
                                                            followedByPhase, count, std::move(onStart)));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (game->extraPhaseStarted(step.data.value(QStringLiteral("id")).toInt())) {
            return QStringLiteral("an extra phase from this effect has already started");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeExtraPhase(step.data.value(QStringLiteral("id")).toInt());
    }
};

} // namespace

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeAddPhaseHandler(); // declared in effect_handler.cpp, not the header
}

std::shared_ptr<const EffectHandler> effecthandlers::makeAddPhaseHandler()
{
    return std::make_shared<AddPhaseHandler>();
}
