// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_REPEAT_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_REPEAT_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `Repeat` / `RepeatEach` link keys read by `repeat.cpp`, `repeat_expand.cpp`, and
/// `link_expand.cpp`.
struct RepeatLineSpec
{
    QString destinationRaw;
    bool hasDestinationZone = false;
    QString destinationZoneRaw;
    bool hasImprint = false;
    bool hasMaxRepeat = false;
    QString maxRepeatRaw;
    QString maxRepeat;
    bool hasOptional = false;
    bool hasRememberChanged = false;
    bool hasRememberDrawn = false;
    bool hasRememberMilled = false;
    bool hasRepeatCheckSVar = false;
    QString repeatCheckSVarRaw;
    QString repeatCheckSVar;
    bool hasRepeatDefined = false;
    QString repeatDefined;
    bool hasRepeatPresent = false;
    QString repeatPresent;
    QString repeatSubAbility;
    QString reveal;
    bool hasStoreSVar = false;
    QString storeSVar;
    QString subAbility;
    bool hasUnlessCost = false;
    bool hasUnlessPayer = false;
    bool hasUnlessSwitched = false;
    bool hasValidTgts = false;

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static RepeatLineSpec parse(const ScriptAbility &ability)
    {
        RepeatLineSpec spec;
        spec.destinationRaw = ability.param(QStringLiteral("Destination"));
        spec.hasDestinationZone = ability.has(QStringLiteral("DestinationZone"));
        spec.destinationZoneRaw = ability.param(QStringLiteral("DestinationZone"));
        spec.hasImprint = ability.has(QStringLiteral("Imprint"));
        spec.hasMaxRepeat = ability.has(QStringLiteral("MaxRepeat"));
        spec.maxRepeatRaw = ability.param(QStringLiteral("MaxRepeat"));
        spec.maxRepeat = spec.maxRepeatRaw.trimmed();
        spec.hasOptional = ability.has(QStringLiteral("Optional"));
        spec.hasRememberChanged = ability.has(QStringLiteral("RememberChanged"));
        spec.hasRememberDrawn = ability.has(QStringLiteral("RememberDrawn"));
        spec.hasRememberMilled = ability.has(QStringLiteral("RememberMilled"));
        spec.hasRepeatCheckSVar = ability.has(QStringLiteral("RepeatCheckSVar"));
        spec.repeatCheckSVarRaw = ability.param(QStringLiteral("RepeatCheckSVar"));
        spec.repeatCheckSVar = spec.repeatCheckSVarRaw.trimmed();
        spec.hasRepeatDefined = ability.has(QStringLiteral("RepeatDefined"));
        spec.repeatDefined = ability.param(QStringLiteral("RepeatDefined")).trimmed();
        spec.hasRepeatPresent = ability.has(QStringLiteral("RepeatPresent"));
        spec.repeatPresent = ability.param(QStringLiteral("RepeatPresent")).trimmed();
        spec.repeatSubAbility = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
        spec.reveal = ability.param(QStringLiteral("Reveal")).trimmed();
        spec.hasStoreSVar = ability.has(QStringLiteral("StoreSVar"));
        spec.storeSVar = ability.param(QStringLiteral("StoreSVar")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.hasUnlessPayer = ability.has(QStringLiteral("UnlessPayer"));
        spec.hasUnlessSwitched = ability.has(QStringLiteral("UnlessSwitched"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const RepeatLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<RepeatLineSpec>(ability, &RepeatLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_REPEAT_LINE_SPEC_H
