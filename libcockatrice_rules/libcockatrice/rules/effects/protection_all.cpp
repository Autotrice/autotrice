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
#include "../rules_primitives.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "protection_all_spec.h"

namespace rules
{

ProtectionAllSpec ProtectionAllSpec::parse(const ScriptAbility &ability)
{
    static const QSet<QString> playerSet = {"You", "Player", "Opponent"};
    const QStringList &colors = wubrgLowerNames();
    ProtectionAllSpec spec;
    spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
    spec.validCards = ability.param(QStringLiteral("ValidCards"));
    spec.hasValidPlayers = ability.has(QStringLiteral("ValidPlayers"));
    spec.validPlayers = ability.param(QStringLiteral("ValidPlayers")).trimmed();
    spec.validPlayersSupported = playerSet.contains(spec.validPlayers);
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.gainsRaw = ability.param(QStringLiteral("Gains")).trimmed();
    spec.choices = ability.param(QStringLiteral("Choices")).trimmed();
    spec.choicesAnyColor = spec.choices == QLatin1String("AnyColor");
    if (spec.gainsRaw == QLatin1String("Everything")) {
        spec.gainsKind = GainsKind::Everything;
    } else if (spec.gainsRaw == QLatin1String("Choice")) {
        spec.gainsKind = GainsKind::Choice;
    } else if (spec.gainsRaw == QLatin1String("ChosenColor")) {
        spec.gainsKind = GainsKind::ChosenColor;
    } else if (spec.gainsRaw == QLatin1String("TargetedCardColor")) {
        spec.gainsKind = GainsKind::TargetedCardColor;
    } else {
        bool ok = !spec.gainsRaw.isEmpty();
        spec.fixedColors = splitTrimmed(spec.gainsRaw, QLatin1Char(','), Qt::KeepEmptyParts);
        for (const QString &part : spec.fixedColors) {
            ok = ok && colors.contains(part);
        }
        spec.gainsKind = ok ? GainsKind::Fixed : GainsKind::Invalid;
    }
    return spec;
}

std::shared_ptr<const ProtectionAllSpec> ProtectionAllSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<ProtectionAllSpec>(ability, ProtectionAllSpec::parse);
}

namespace
{

QStringList checkProtectionAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards", "ValidPlayers", "ValidTgts", "Gains", "Choices"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const ProtectionAllSpec> spec = ProtectionAllSpec::cached(ability);
    // Everything: protection from everything, for players only (the permanent keyword is not modelled).
    const bool everything = spec->gainsKind == ProtectionAllSpec::GainsKind::Everything;
    const bool colorsOfTarget = spec->gainsKind == ProtectionAllSpec::GainsKind::TargetedCardColor;
    if (spec->hasValidTgts && (!colorsOfTarget || spec->validTgts.players != TargetSpec::None)) {
        reasons.append(QStringLiteral("targets:ProtectionAll"));
    }
    if (spec->hasValidPlayers && !spec->validPlayersSupported) {
        reasons.append(QStringLiteral("param:ProtectionAll.ValidPlayers"));
    }
    if (!spec->hasValidCards && !spec->hasValidPlayers) {
        reasons.append(QStringLiteral("valid:ProtectionAll.nothing-valid"));
    }
    if (everything) {
        if (!spec->hasValidPlayers || spec->hasValidCards) {
            reasons.append(QStringLiteral("param:ProtectionAll.Gains"));
        }
    } else if (spec->gainsKind == ProtectionAllSpec::GainsKind::Choice) {
        if (!spec->choicesAnyColor) {
            reasons.append(QStringLiteral("param:ProtectionAll.Choices"));
        }
    } else if (spec->gainsKind == ProtectionAllSpec::GainsKind::Invalid) {
        reasons.append(QStringLiteral("param:ProtectionAll.Gains"));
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
