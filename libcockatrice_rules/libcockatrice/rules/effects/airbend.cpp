// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Airbend (Avatar: The Last Airbender): the support side. The resolve side is game/effects/airbend_handler.cpp in
// the network library.
//
// "To airbend a permanent or card, exile it. If a card is exiled this way, its owner may cast it from exile by paying
// {2} rather than paying its mana cost."
// Supported: the targets (ValidTgts$, one or several, up to N with TargetMin$/TargetMax$, TgtZone$ Battlefield and/or
// Stack) or a Defined$ subject (Targeted, TriggeredTarget, Valid <selector>...). Player targets and every other
// parameter are refused with their own reason.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkAirbend(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined"};
    // TgtZone$ is read here rather than by the shared target reader: the Airbend handler picks the target on the
    // battlefield, on a stack, or on both.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("TgtZone"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (ability.has(QStringLiteral("TgtZone"))) {
        if (!ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("param:Airbend.TgtZone"));
        }
        for (const QString &raw : ability.param(QStringLiteral("TgtZone")).split(QLatin1Char(','))) {
            const QString zone = raw.trimmed();
            if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Stack")) {
                reasons.append(QStringLiteral("param:Airbend.TgtZone.") + zone);
            }
        }
    }
    if (!ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined"))) {
        reasons.append(QStringLiteral("targets:none"));
    }
    return reasons;
}

} // namespace

void registerAirbendChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAirbend(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAirbend;
    check.changesBoard = true;
    registry.add(QStringLiteral("Airbend"), check);
}

} // namespace rules
