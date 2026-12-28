// AddTurn, SkipTurn and SkipPhase: the resolve side. The support side is libcockatrice/rules/effects/extra_turn.cpp.
//
// AddTurn queues NumTurns$ extra turns for each named player (CR 500.7): they are taken right after the current turn,
// the most recently added first. `SkipUntap$ True` starts each of those turns without its untap step. SkipTurn makes
// each named player skip their next NumTurns$ turns (CR 500.11). The state is Server_Game::extraTurnQueue /
// turnsToSkip; undo takes back exactly what the resolve added, and refuses once one of those extra turns has started
// or one of those skips has been used.
//
// SkipPhase makes each named player skip a draw step, an untap step, a combat phase or a main phase
// (Server_Game::addPhaseSkip); undo removes the skip, and refuses once it has skipped something or ended with its
// turn.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QStringList>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <optional>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("ExtraTurn");
/// More turns than this in one resolve is refused: nobody means a hundred extra turns.
constexpr int kMaxTurns = 20;

class ExtraTurnEffect : public PlannedEffect
{
public:
    ExtraTurnEffect(Server_Game *_game,
                    QList<int> _players,
                    int _count,
                    bool _skip,
                    bool _skipUntap,
                    std::optional<EffectStatic> _delayedTrigger = std::nullopt)
        : game(_game), players(std::move(_players)), count(_count), skip(_skip), skipUntap(_skipUntap),
          delayedTrigger(std::move(_delayedTrigger))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QStringList entries;
        for (int id : players) {
            if (skip) {
                game->addTurnsToSkip(id, count);
            } else {
                game->addExtraTurns(id, count, skipUntap, delayedTrigger ? &*delayedTrigger : nullptr);
            }
            entries.append(QString::number(id));
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = players.first();
        step.data.insert(QStringLiteral("players"), entries);
        step.data.insert(QStringLiteral("count"), count);
        step.data.insert(QStringLiteral("skip"), skip);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<int> players;
    int count;
    bool skip;
    bool skipUntap;
    std::optional<EffectStatic> delayedTrigger;
};

using PhaseSkipSpan = Server_Game::PhaseSkipSpan;

/// What a SkipPhase link skips and when. False for the shapes the support side (extra_turn.cpp) refuses.
bool readPhaseSkip(const rules::ScriptAbility &link, quint32 &phaseMask, PhaseSkipSpan &span)
{
    const QString step = link.param(QStringLiteral("Step")).trimmed();
    const QString phase = link.param(QStringLiteral("Phase")).trimmed();
    if (step == QLatin1String("Draw") && phase.isEmpty()) {
        phaseMask = 1u << 2;
    } else if (step == QLatin1String("Untap") && phase.isEmpty()) {
        phaseMask = 1u << 0;
    } else if (step.isEmpty() && phase == QLatin1String("BeginCombat")) {
        phaseMask = 0; // beginning of combat through end of combat
        for (int p = 4; p <= 8; ++p) {
            phaseMask |= 1u << p;
        }
    } else if (step.isEmpty() && phase == QLatin1String("Main")) {
        phaseMask = (1u << 3) | (1u << 9); // both main phases
    } else {
        return false;
    }
    const QString start = link.param(QStringLiteral("Start")).trimmed();
    const QString duration = link.param(QStringLiteral("Duration")).trimmed();
    if (duration == QLatin1String("UntilTheEndOfTargetedNextTurn")) {
        span = PhaseSkipSpan::WholeNextTurn;
        return start == QLatin1String("FromNext") && link.has(QStringLiteral("ValidTgts"));
    }
    if (duration.isEmpty()) {
        span = PhaseSkipSpan::NextOne;
    } else if (duration == QLatin1String("NextThisTurn")) {
        span = PhaseSkipSpan::NextOneThisTurn;
    } else if (duration == QLatin1String("EndOfTurn")) {
        span = PhaseSkipSpan::WholeTurn;
    } else {
        return false;
    }
    return start.isEmpty();
}

class SkipPhaseEffect : public PlannedEffect
{
public:
    SkipPhaseEffect(Server_Game *_game, QList<int> _players, quint32 _phaseMask, PhaseSkipSpan _span)
        : game(_game), players(std::move(_players)), phaseMask(_phaseMask), span(_span)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QStringList entries;
        for (int id : players) {
            entries.append(QString::number(game->addPhaseSkip(id, phaseMask, span)));
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = players.first();
        step.data.insert(QStringLiteral("phaseSkips"), entries);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<int> players;
    quint32 phaseMask;
    PhaseSkipSpan span;
};

/// BEGINPHASE-OPTIONAL: the player accepted "you may skip your draw step" as the step began, so the step ends now and
/// the game goes on to the first main phase (the same redirect a standing skip makes). Only the player's own draw step
/// that is under way is left; anything else (the step is over, or it is someone else's turn) does nothing.
class SkipCurrentStepEffect : public PlannedEffect
{
public:
    SkipCurrentStepEffect(Server_Game *_game, int _playerId, int _phase)
        : game(_game), playerId(_playerId), phase(_phase)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (game->getActivePlayer() != playerId || game->getActivePhase() != phase) {
            return;
        }
        game->setActivePhase(phase + 1);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = playerId;
        step.data.insert(QStringLiteral("stepLeft"), phase);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    int playerId;
    int phase;
};

class ExtraTurnHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AddTurn"), QStringLiteral("SkipTurn"), QStringLiteral("SkipPhase")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<Server_Player *> affected;
        if (ctx.targeted) {
            if (!ctx.targetPlayer) {
                return QStringLiteral("%1 needs a player target, not a card").arg(link.api);
            }
            affected.append(ctx.targetPlayer);
        } else if (ctx.definedPlayers) {
            affected = ctx.definedPlayers(link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed());
        }
        if (link.api == QLatin1String("SkipPhase")) {
            if (link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("CurrentStep")) {
                if (link.param(QStringLiteral("Step")).trimmed() != QLatin1String("Draw")) {
                    return QStringLiteral("%1 skips something the server can't follow; resolve it by hand")
                        .arg(link.api);
                }
                for (const Server_Player *p : affected) {
                    // CR 614.1: "if you do" must not run its body when the step is not skipped.
                    if (ctx.game->getActivePlayer() != p->getPlayerId() || ctx.game->getActivePhase() != 2) {
                        return QStringLiteral(
                                   "%1 can only skip the draw step while it is under way; resolve it by hand")
                            .arg(link.api);
                    }
                    out.effects.append(std::make_shared<SkipCurrentStepEffect>(ctx.game, p->getPlayerId(), 2));
                }
                return {};
            }
            quint32 phaseMask = 0;
            PhaseSkipSpan span = PhaseSkipSpan::NextOne;
            if (!readPhaseSkip(link, phaseMask, span)) {
                return QStringLiteral("%1 skips something the server can't follow; resolve it by hand").arg(link.api);
            }
            QList<int> ids;
            for (const Server_Player *p : affected) {
                ids.append(p->getPlayerId());
            }
            if (!ids.isEmpty()) {
                if (ctx.library) {
                    const QString sourceName =
                        ctx.spell ? effecthandlers::nameOf(ctx.spell) : effecthandlers::nameOf(ctx.sourcePermanent);
                    effectsupport::EventSubject skipped;
                    for (int phase = 0; phase < 32; ++phase) {
                        if (phaseMask & (1u << phase)) {
                            skipped.phases.append(phase);
                        }
                    }
                    for (const Server_Player *p : affected) {
                        skipped.player = p;
                        if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                                ctx.game, *ctx.library, ctx.players, rules::ReplacementSpec::BeginPhaseEvent, nullptr,
                                {}, {}, false, false, sourceName, link.api, QStringLiteral("resolve"), nullptr,
                                skipped);
                            !gate.allowed()) {
                            return gate.reason;
                        }
                    }
                }
                out.effects.append(std::make_shared<SkipPhaseEffect>(ctx.game, ids, phaseMask, span));
            }
            return {};
        }
        if (affected.isEmpty()) {
            return {};
        }
        int count = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("NumTurns"), ctx, &count, QStringLiteral("1"))) {
            return QStringLiteral("%1 has a number of turns the server can't work out; resolve it by hand")
                .arg(link.api);
        }
        if (count > kMaxTurns) {
            return QStringLiteral("%1 names %2 turns; do it by hand").arg(link.api).arg(count);
        }
        if (count <= 0) {
            return {};
        }
        if (ctx.library) {
            const QString sourceName =
                ctx.spell ? effecthandlers::nameOf(ctx.spell) : effecthandlers::nameOf(ctx.sourcePermanent);
            for (const Server_Player *p : affected) {
                if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                        ctx.game, *ctx.library, ctx.players, rules::ReplacementSpec::BeginTurnEvent, nullptr, {}, {},
                        false, false, sourceName, link.api, QStringLiteral("resolve"), nullptr, {p, {}});
                    !gate.allowed()) {
                    return gate.reason;
                }
            }
        }
        QList<int> ids;
        for (const Server_Player *p : affected) {
            ids.append(p->getPlayerId());
        }
        std::optional<EffectStatic> delayedTrigger;
        if (link.api == QLatin1String("AddTurn") && (link.has(QStringLiteral("ExtraTurnDelayedTrigger")) ||
                                                     link.has(QStringLiteral("ExtraTurnDelayedTriggerExecute")))) {
            const rules::CardFace *spellFace =
                ctx.spell && ctx.library ? serverrules::printedFaceOf(*ctx.library, ctx.spell) : nullptr;
            const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
            Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
            if (!source && ctx.spell) {
                auto *left = qobject_cast<Server_Card *>(ctx.spell->getOfferedEvent().newCard.data());
                source = left && left->getName() == ctx.spell->getName() ? left : nullptr;
            }
            if (!svars || !source || !source->getZone() || !source->getZone()->getPlayer() || !ctx.caster ||
                !ctx.library) {
                return QStringLiteral("the source of this extra turn's delayed trigger has left; do it by hand");
            }
            const QString triggerSvar = link.param(QStringLiteral("ExtraTurnDelayedTrigger")).trimmed();
            const QString explicitExec = link.param(QStringLiteral("ExtraTurnDelayedTriggerExecute")).trimmed();
            const rules::CardFace *sourceFace = serverrules::printedFaceOf(*ctx.library, source);
            if (triggerSvar.isEmpty() || !svars->contains(triggerSvar) || !sourceFace ||
                sourceFace->svars.value(triggerSvar) != svars->value(triggerSvar)) {
                return QStringLiteral("the face this extra turn's delayed trigger comes from is not known; do it by "
                                      "hand");
            }
            const rules::ScriptAbility triggerLine =
                rules::extraTurnDelayedTriggerLine(svars->value(triggerSvar), explicitExec);
            const QString execSvar = triggerLine.param(QStringLiteral("Execute")).trimmed();
            if (!triggerLine.isValid() || execSvar.isEmpty() || !svars->contains(execSvar)) {
                return QStringLiteral("this extra turn's delayed trigger is done by hand");
            }
            EffectStatic entry;
            entry.controllerId = ctx.caster->getPlayerId();
            entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
            entry.sourceCardId = source->getId();
            entry.sourceCard = source;
            entry.sourceObject = source;
            entry.sourceRecorded = true;
            entry.triggers = {triggerSvar};
            entry.delayed = true;
            entry.extraTurnDelayed = true;
            entry.delayedExecute = explicitExec;
            entry.detachedSource = true;
            entry.sourceName = !source->getCopyOf().isEmpty() ? source->getCopyOf() : source->getName();
            entry.sourceProviderId = source->getProviderId();
            entry.sourceActiveFace = source->getActiveFace();
            entry.sourceCopyOf = source->getCopyOf();
            entry.sourceTokenScript = source->getTokenScript();
            entry.duration = serverrules::Duration(); // EndOfTurn of the extra turn itself
            entry.armed = true;
            delayedTrigger = std::move(entry);
        }
        out.effects.append(std::make_shared<ExtraTurnEffect>(
            ctx.game, ids, count, link.api == QLatin1String("SkipTurn"),
            link.param(QStringLiteral("SkipUntap")).trimmed() == QLatin1String("True"), std::move(delayedTrigger)));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.contains(QStringLiteral("stepLeft"))) {
            return QStringLiteral("the step this skipped has already been left");
        }
        for (const QString &id : step.data.value(QStringLiteral("phaseSkips")).toStringList()) {
            if (!game->phaseSkipUnused(id.toInt())) {
                return QStringLiteral("a skipped step or phase from this effect has already been skipped or is over");
            }
        }
        const int count = step.data.value(QStringLiteral("count")).toInt();
        const bool skip = step.data.value(QStringLiteral("skip")).toBool();
        QMap<int, int> need;
        for (const QString &id : step.data.value(QStringLiteral("players")).toStringList()) {
            need[id.toInt()] += count;
        }
        for (auto it = need.constBegin(); it != need.constEnd(); ++it) {
            const int have = skip ? game->getTurnsToSkip(it.key()) : game->getExtraTurnQueue().count(it.key());
            if (have < it.value()) {
                return skip ? QStringLiteral("a skipped turn from this effect has already been skipped")
                            : QStringLiteral("an extra turn from this effect has already started");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        for (const QString &id : step.data.value(QStringLiteral("phaseSkips")).toStringList()) {
            game->removePhaseSkip(id.toInt());
        }
        const int count = step.data.value(QStringLiteral("count")).toInt();
        const bool skip = step.data.value(QStringLiteral("skip")).toBool();
        for (const QString &id : step.data.value(QStringLiteral("players")).toStringList()) {
            if (skip) {
                game->removeTurnsToSkip(id.toInt(), count);
            } else {
                game->removeExtraTurns(id.toInt(), count);
            }
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeExtraTurnHandler()
{
    return std::make_shared<ExtraTurnHandler>();
}
