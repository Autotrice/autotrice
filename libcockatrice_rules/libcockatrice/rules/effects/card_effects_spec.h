// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CARD_EFFECTS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CARD_EFFECTS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the chain/targeting/trigger keys read by `server_card_effects.cpp`.
struct CardEffectsSpec
{
    bool canRepeatModes = false;
    QStringList choices;
    bool hasClearNotedCardsFor = false;
    QString clearNotedCardsForRaw;
    bool hasExcessSVar = false;
    QString excessSVar;
    bool rememberChanged = false;
    bool rememberLKI = false;
    bool rememberTargets = false;
    QString subAbility;
    bool hasTargetingPlayer = false;
    QString targetingPlayer;
    bool targetingPlayerControls = false;
    bool targetsAtRandom = false;
    QString tgtPrompt;
    bool hasValidTgts = false;
    QString validTgtsRaw;
    QString validTgts;
    int repeatLinks = 0;
    bool hasRepeatPass = false;
    bool cantFizzle = false;
    QString execute;
    bool radiance = false;
    bool rememberDamaged = false;
    QString unlessCost;
    QString validCard;

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static CardEffectsSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        CardEffectsSpec spec;
        spec.canRepeatModes = ability.param(QStringLiteral("CanRepeatModes"))
                                  .trimmed()
                                  .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.choices = ability.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        spec.hasClearNotedCardsFor = ability.has(QStringLiteral("ClearNotedCardsFor"));
        spec.clearNotedCardsForRaw = ability.param(QStringLiteral("ClearNotedCardsFor"));
        spec.hasExcessSVar = ability.has(QStringLiteral("ExcessSVar"));
        spec.excessSVar = ability.param(QStringLiteral("ExcessSVar")).trimmed();
        spec.rememberChanged = saysTrue(ability.param(QStringLiteral("RememberChanged")));
        spec.rememberLKI = saysTrue(ability.param(QStringLiteral("RememberLKI")));
        spec.rememberTargets = saysTrue(ability.param(QStringLiteral("RememberTargets")));
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasTargetingPlayer = ability.has(QStringLiteral("TargetingPlayer"));
        spec.targetingPlayer = ability.param(QStringLiteral("TargetingPlayer")).trimmed();
        spec.targetingPlayerControls = saysTrue(ability.param(QStringLiteral("TargetingPlayerControls")));
        spec.targetsAtRandom = saysTrue(ability.param(QStringLiteral("TargetsAtRandom")));
        spec.tgtPrompt = ability.param(QStringLiteral("TgtPrompt")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        spec.validTgts = spec.validTgtsRaw.trimmed();
        spec.repeatLinks = ability.param(QStringLiteral("__RepeatLinks")).toInt();
        spec.hasRepeatPass = ability.has(QStringLiteral("__RepeatPass"));
        spec.cantFizzle = saysTrue(ability.param(QStringLiteral("CantFizzle")));
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.radiance = saysTrue(ability.param(QStringLiteral("Radiance")));
        spec.rememberDamaged = saysTrue(ability.param(QStringLiteral("RememberDamaged")));
        spec.unlessCost = ability.param(QStringLiteral("UnlessCost")).trimmed();
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CardEffectsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CardEffectsSpec>(ability, &CardEffectsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CARD_EFFECTS_SPEC_H
