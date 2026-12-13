#ifndef COCKATRICE_SERVER_GUARDED_EFFECT_H
#define COCKATRICE_SERVER_GUARDED_EFFECT_H

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_game.h"
#include "../server_rules_support.h"
#include "link_condition_gate.h"

#include <QList>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <QString>
#include <functional>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/static_condition.h>
#include <memory>

/**
 * F1-3: a step's condition is measured when that step runs, not when the chain is planned.
 *
 * A link whose `ConditionCheckSVar$` or `ConditionPresent$` family reads something an earlier link of the same resolve
 * changes is planned in full, and its effects are wrapped in a GuardedEffect. The guard reads the board at that moment
 * with a fresh context (the planning one carries predicted tokens and counters, which would count twice), then runs the
 * real effects or does nothing. A skipped guard adds no undo entry, and the effects it runs add theirs to the same
 * record, so the whole chain still undoes as one unit.
 */
namespace linkgate
{

/// The refusal check() gives when a gate reads what an earlier link writes. The resolver turns exactly this into a
/// guard where it can; every other refusal stays.
const QString &dependsOnEarlier();

/// Measures the gate of @p links[@p index] the way check() does but as if no earlier link had run: for a guard that
/// reads the live board when the step runs (or, at planning, to find out whether the gate can be read at all). Returns
/// an empty string (the link runs), skip() (the gate fails), or the refusal reason (the gate can't be read).
QString measureNow(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &ctx);

} // namespace linkgate

namespace guardedeffect
{

/// What the guard found when its step ran.
enum class Verdict
{
    Run,        ///< the condition holds
    Skip,       ///< the condition fails: the step does nothing
    Unreadable, ///< the condition could not be read now: the step is left to the players
};

/// True when a registered handler family resolves @p link: only those plan effects a guard can wrap.
inline bool hasHandler(const rules::ScriptAbility &link)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
    return handler && handler->handles(link);
}

/// The condition parameters of @p link as one comparable text; empty when it has none.
inline QString conditionOf(const rules::ScriptAbility &link)
{
    QStringList parts;
    for (const auto &pair : link.params) {
        if (pair.first.startsWith(QLatin1String("Condition"))) {
            parts.append(pair.first + QLatin1Char('=') + pair.second.trimmed());
        }
    }
    parts.sort();
    return parts.join(QLatin1Char('|'));
}

/// True when every link after @p index is either one that changes nothing a condition can read, or a guarded link with
/// the very same condition, so that skipping this step cannot leave a later step working from a result that never
/// happened (rule 4 of the design).
inline bool laterLinksAgree(const QList<rules::ScriptAbility> &links, int index)
{
    const QString condition = conditionOf(links.at(index));
    for (int later = index + 1; later < links.size(); ++later) {
        const rules::ScriptAbility &next = links.at(later);
        if (rules::linkfacts::Writes::isNeutral(next.api)) {
            continue;
        }
        if (condition.isEmpty() || conditionOf(next) != condition || !hasHandler(next)) {
            return false;
        }
    }
    return true;
}

/// True when some link before @p index may have changed the board (anything not on the neutral list; an effect missing
/// from the write table counts as writing everything).
inline bool earlierLinkWrites(const QList<rules::ScriptAbility> &links, int index)
{
    for (int i = 0; i < index && i < links.size(); ++i) {
        if (!rules::linkfacts::Writes::isNeutral(links.at(i).api)) {
            return true;
        }
    }
    return false;
}

/// Reads a link's condition against the live board. Built at planning, called when the step runs.
using Reader = std::function<Verdict(GameEventStorage &ges)>;

/// The context a guard measures with when its step runs: everything the planning context knew about who is resolving
/// what, and nothing it predicted (no planned tokens, counters, damage or departures).
inline EffectPlanContext freshContext(const EffectPlanContext &planning)
{
    EffectPlanContext fresh;
    fresh.game = planning.game;
    fresh.caster = planning.caster;
    fresh.library = planning.library;
    fresh.spell = planning.spell;
    fresh.svars = planning.svars;
    fresh.sourcePermanent = planning.sourcePermanent;
    fresh.triggeredCard = planning.triggeredCard;
    fresh.triggeredSpell = planning.triggeredSpell;
    fresh.excludeFromBoard = planning.excludeFromBoard;
    fresh.definedPlayers = planning.definedPlayers;
    fresh.chosenPlayer = planning.chosenPlayer;
    fresh.targetedOwner = planning.targetedOwner;
    fresh.targetedController = planning.targetedController;
    fresh.targeted = planning.targeted;
    fresh.targetPlayer = planning.targetPlayer;
    fresh.targetCard = planning.targetCard;
    fresh.targetController = planning.targetController;
    fresh.targets = planning.targets;
    fresh.targetZone = planning.targetZone;
    fresh.parentTargetCard = planning.parentTargetCard;
    fresh.parentTargetController = planning.parentTargetController;
    fresh.parentTargets = planning.parentTargets;
    fresh.remembered = planning.remembered;
    fresh.isLeaving = [](const Server_Card *) { return false; };
    fresh.markLeaving = [](const Server_Card *) {};
    fresh.isDamaged = [](const Server_Card *) { return false; };
    fresh.markDamaged = [](Server_Card *, int) {};
    fresh.ask = [](const PromptSpec &, QStringList &) { return false; };
    fresh.askRevealingDraw = fresh.ask;
    return fresh;
}

/// True when @p text reads power or toughness, which static abilities may tie to the board: the guard then brings the
/// derived values up to date before it reads them.
inline bool readsPowerOrToughness(const QString &text, const QMap<QString, QString> &svars)
{
    QString all = text;
    for (const QString &name : text.split(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]+")), Qt::SkipEmptyParts)) {
        all += QLatin1Char(' ') + svars.value(name);
    }
    return all.contains(QLatin1String("Power"), Qt::CaseInsensitive) ||
           all.contains(QLatin1String("Toughness"), Qt::CaseInsensitive);
}

/// A reader for `ConditionCheckSVar$` / `ConditionSVarCompare$` of @p link (the same two reads the resolver makes at
/// planning, against the live board).
inline Reader checkSvarReader(const rules::ScriptAbility &link, const EffectPlanContext &planning)
{
    auto svars = std::make_shared<QMap<QString, QString>>(planning.svars ? *planning.svars
                                                                         : QMap<QString, QString>());
    const bool statics = readsPowerOrToughness(link.param(QStringLiteral("ConditionCheckSVar")), *svars) ||
                         readsPowerOrToughness(link.param(QStringLiteral("ConditionSVarCompare")), *svars);
    return [link, svars, statics, planning](GameEventStorage &ges) {
        rules::ConditionCompare cmp; // Forge default: GE 1
        if (link.has(QStringLiteral("ConditionSVarCompare")) &&
            !rules::ConditionCompare::parse(link.param(QStringLiteral("ConditionSVarCompare")), cmp)) {
            return Verdict::Unreadable;
        }
        if (statics && planning.game) {
            planning.game->recomputeStatics(ges);
        }
        EffectPlanContext fresh = freshContext(planning);
        fresh.svars = svars.get();
        fresh.players = serverrules::livePlayers(planning.game);
        int left = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("ConditionCheckSVar"), fresh, &left)) {
            return Verdict::Unreadable;
        }
        int right = cmp.value;
        if (!cmp.operandSVar.isEmpty() && !effectsupport::evalAmount(cmp.operandSVar, fresh, &right)) {
            return Verdict::Unreadable;
        }
        return cmp.test(left, right) ? Verdict::Run : Verdict::Skip;
    };
}

/// A reader for the `ConditionPresent$` family of @p links[@p index] (linkgate::measureNow).
inline Reader gateReader(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &planning)
{
    auto copy = std::make_shared<QList<rules::ScriptAbility>>(links);
    auto svars = std::make_shared<QMap<QString, QString>>(planning.svars ? *planning.svars
                                                                         : QMap<QString, QString>());
    return [copy, index, svars, planning](GameEventStorage &ges) {
        if (planning.game) {
            planning.game->recomputeStatics(ges);
        }
        EffectPlanContext fresh = freshContext(planning);
        fresh.svars = svars.get();
        fresh.players = serverrules::livePlayers(planning.game);
        const QString verdict = linkgate::measureNow(*copy, index, fresh);
        if (verdict.isEmpty()) {
            return Verdict::Run;
        }
        return verdict == linkgate::skip() ? Verdict::Skip : Verdict::Unreadable;
    };
}

} // namespace guardedeffect

/// Runs the effects of one link only if its condition holds when this step is reached. A skipped step changes nothing
/// and adds no undo entry; a step whose condition can't be read now is skipped too, and reported as a partial resolve
/// (what already happened stays, and the whole resolve still undoes as one unit).
class GuardedEffect : public PlannedEffect
{
public:
    GuardedEffect(guardedeffect::Reader _reader,
                  QList<std::shared_ptr<PlannedEffect>> _inner,
                  int _playerId,
                  QString _cardName,
                  QString _what)
        : reader(std::move(_reader)), inner(std::move(_inner)), playerId(_playerId), cardName(std::move(_cardName)),
          what(std::move(_what))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        switch (reader(ges)) {
            case guardedeffect::Verdict::Skip:
                return;
            case guardedeffect::Verdict::Unreadable: {
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_name(cardName.toStdString());
                notice.set_value(0);
                notice.set_reason(QStringLiteral("%1 could not be checked when it was reached; do it by hand")
                                      .arg(what)
                                      .toStdString());
                ges.enqueueGameEvent(notice, playerId);
                return;
            }
            case guardedeffect::Verdict::Run:
                break;
        }
        for (const std::shared_ptr<PlannedEffect> &effect : inner) {
            effect->execute(ges, undoSteps);
        }
    }

private:
    guardedeffect::Reader reader;
    QList<std::shared_ptr<PlannedEffect>> inner;
    int playerId;
    QString cardName;
    QString what;
};

#endif
