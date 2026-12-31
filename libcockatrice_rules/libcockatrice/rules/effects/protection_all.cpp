// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ProtectionAll: the support side. The resolve side is game/effects/protection_all_handler.cpp in the network library.
//
// "Creatures you control gain protection from the colour of your choice until end of turn": every permanent matching
// ValidCards$ gets the keyword until end of turn. Gains$ is a fixed colour list, `Choice` with `Choices$ AnyColor`, or
// `ChosenColor` (the colour the ability's permanent chose), or `TargetedCardColor` (each colour of the target, which
// this link or an earlier one chose). `ValidPlayers$ You|Player|Opponent` gives the same protection to those players;
// `Gains$ Everything` (players only) gives protection from everything.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkProtectionAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards", "ValidPlayers", "ValidTgts", "Gains", "Choices"};
    static const QSet<QString> colors = {"white", "blue", "black", "red", "green"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    static const QSet<QString> playerSet = {"You", "Player", "Opponent"};
    const QString gains = ability.param(QStringLiteral("Gains")).trimmed();
    // Everything: protection from everything, for players only (the permanent keyword is not modelled).
    const bool everything = gains == QLatin1String("Everything");
    const bool colorsOfTarget = gains == QLatin1String("TargetedCardColor");
    if (ability.has(QStringLiteral("ValidTgts")) &&
        (!colorsOfTarget ||
         TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None)) {
        reasons.append(QStringLiteral("targets:ProtectionAll"));
    }
    if (ability.has(QStringLiteral("ValidPlayers")) &&
        !playerSet.contains(ability.param(QStringLiteral("ValidPlayers")).trimmed())) {
        reasons.append(QStringLiteral("param:ProtectionAll.ValidPlayers"));
    }
    if (!ability.has(QStringLiteral("ValidCards")) && !ability.has(QStringLiteral("ValidPlayers"))) {
        reasons.append(QStringLiteral("valid:ProtectionAll.nothing-valid"));
    }
    if (everything) {
        if (!ability.has(QStringLiteral("ValidPlayers")) || ability.has(QStringLiteral("ValidCards"))) {
            reasons.append(QStringLiteral("param:ProtectionAll.Gains"));
        }
    } else if (gains == QLatin1String("Choice")) {
        if (ability.param(QStringLiteral("Choices")).trimmed() != QLatin1String("AnyColor")) {
            reasons.append(QStringLiteral("param:ProtectionAll.Choices"));
        }
    } else if (gains != QLatin1String("ChosenColor") && !colorsOfTarget) {
        bool ok = !gains.isEmpty();
        for (const QString &part : gains.split(QLatin1Char(','))) {
            ok = ok && colors.contains(part.trimmed());
        }
        if (!ok) {
            reasons.append(QStringLiteral("param:ProtectionAll.Gains"));
        }
    }
    return reasons;
}

} // namespace

void registerProtectionAllChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkProtectionAll);
    check.changesBoard = true;
    registry.add(QStringLiteral("ProtectionAll"), check);
}

} // namespace rules
