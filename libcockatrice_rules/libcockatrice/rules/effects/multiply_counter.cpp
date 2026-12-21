// MultiplyCounter ("double the number of each kind of counter on target permanent"): the support side. The resolve
// side is game/effects/multiply_counter_handler.cpp in the network library.
//
//  - `Multiplier$ N` (an integer, 2 when absent): each kind ends up with N times as many counters.
//  - `CounterType$ K`: only that kind is multiplied; absent means every kind the permanent has.
// The subject comes from an arrow or from Defined$ (Self when absent). Counters on players (`Defined$ You`) stay
// manual.

#include "../effect_registry.h"
#include "../target_spec.h"

#include <libcockatrice/rules/player_spec.h>

namespace rules
{

namespace
{

QStringList checkMultiplyCounter(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"CounterType", "Multiplier", "Defined",
                                          "ValidTgts",   "TargetMin",  "TargetMax"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("Multiplier"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("Multiplier")).trimmed().toInt(&ok);
        if (!ok || n < 1) {
            reasons.append(QStringLiteral("expr:MultiplyCounter.Multiplier"));
        }
    }
    if (ability.has(QStringLiteral("CounterType"))) {
        const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
        if (kind.isEmpty() || kind.contains(QLatin1Char(',')) || kind == QLatin1String("Any") ||
            kind == QLatin1String("All") || kind == QLatin1String("ExistingCounter")) {
            reasons.append(QStringLiteral("counter:MultiplyCounter.type"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (ability.has(QStringLiteral("Defined"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        // Counters go on cards: a plain player subject (Defined$ You) has no card for the resolver to change,
        // so it stays manual even though the shared post-pass knows the word.
        const PlayerSpec::Kind whoKind = PlayerSpec::parse(who).kind;
        if (whoKind == PlayerSpec::Kind::You || whoKind == PlayerSpec::Kind::Each ||
            whoKind == PlayerSpec::Kind::Opponents) {
            reasons.append(QStringLiteral("param:MultiplyCounter.Defined-player"));
        }
    }
    return reasons;
}

} // namespace

void registerMultiplyCounterChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkMultiplyCounter;
    check.changesBoard = true;
    registry.add(QStringLiteral("MultiplyCounter"), check);
}

} // namespace rules
