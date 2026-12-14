// AddTurn, SkipTurn and SkipPhase: the resolve side. The support side is libcockatrice/rules/effects/extra_turn.cpp.
//
// AddTurn queues NumTurns$ extra turns for each named player (CR 500.7): they are taken right after the current turn,
// the most recently added first. SkipTurn makes each named player skip their next NumTurns$ turns (CR 500.11). The
// state is Server_Game::extraTurnQueue / turnsToSkip; undo takes back exactly what the resolve added, and refuses
// once one of those extra turns has started or one of those skips has been used.
//
// SkipPhase makes each named player skip a draw step or combat phase (Server_Game::addPhaseSkip); undo removes the
// skip, and refuses once it has skipped something or ended with its turn.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QStringList>
#include <libcockatrice/rules/replacement_spec.h>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("ExtraTurn");
/// More turns than this in one resolve is refused: nobody means a hundred extra turns.
constexpr int kMaxTurns = 20;

class ExtraTurnEffect : public PlannedEffect
{
public:
    ExtraTurnEffect(Server_Game *_game, QList<int> _players, int _count, bool _skip)
        : game(_game), players(std::move(_players)), count(_count), skip(_skip)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QStringList entries;
        for (int id : players) {
            if (skip) {
                game->addTurnsToSkip(id, count);
            } else {
                game->addExtraTurns(id, count);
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
};

using PhaseSkipSpan = Server_Game::PhaseSkipSpan;

/// What a SkipPhase link skips and when. False for the shapes the support side (extra_turn.cpp) refuses.
bool readPhaseSkip(const rules::ScriptAbility &link, int &firstPhase, int &lastPhase, PhaseSkipSpan &span)
{
    const QString step = link.param(QStringLiteral("Step")).trimmed();
    const QString phase = link.param(QStringLiteral("Phase")).trimmed();
    if (step == QLatin1String("Draw") && phase.isEmpty()) {
        firstPhase = lastPhase = 2;
    } else if (step.isEmpty() && phase == QLatin1String("BeginCombat")) {
        firstPhase = 4; // beginning of combat through end of combat
        lastPhase = 8;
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
    SkipPhaseEffect(Server_Game *_game, QList<int> _players, int _firstPhase, int _lastPhase, PhaseSkipSpan _span)
        : game(_game), players(std::move(_players)), firstPhase(_firstPhase), lastPhase(_lastPhase), span(_span)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QStringList entries;
        for (int id : players) {
            entries.append(QString::number(game->addPhaseSkip(id, firstPhase, lastPhase, span)));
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
    int firstPhase;
    int lastPhase;
    PhaseSkipSpan span;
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
            int firstPhase = -1;
            int lastPhase = -1;
            PhaseSkipSpan span = PhaseSkipSpan::NextOne;
            if (!readPhaseSkip(link, firstPhase, lastPhase, span)) {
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
                    if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                            ctx.game, *ctx.library, ctx.players, rules::ReplacementSpec::BeginPhaseEvent, nullptr, {},
                            {}, false, false, sourceName, link.api, QStringLiteral("resolve"));
                        !gate.allowed()) {
                        return gate.reason;
                    }
                }
                out.effects.append(std::make_shared<SkipPhaseEffect>(ctx.game, ids, firstPhase, lastPhase, span));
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
            if (const effectsupport::EventGateResult gate = effectsupport::eventGate(
                    ctx.game, *ctx.library, ctx.players, rules::ReplacementSpec::BeginTurnEvent, nullptr, {}, {}, false,
                    false, sourceName, link.api, QStringLiteral("resolve"));
                !gate.allowed()) {
                return gate.reason;
            }
        }
        QList<int> ids;
        for (const Server_Player *p : affected) {
            ids.append(p->getPlayerId());
        }
        out.effects.append(
            std::make_shared<ExtraTurnEffect>(ctx.game, ids, count, link.api == QLatin1String("SkipTurn")));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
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
