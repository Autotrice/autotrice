// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RULES_SUPPORT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RULES_SUPPORT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the script-line keys read by `server_rules_support.cpp`.
struct RulesSupportSpec
{
    bool noRegen = false;
    bool hasAddColor = false;
    QString addColorRaw;
    bool hasAddHiddenKeyword = false;
    bool hasAddKeyword = false;
    bool hasAddStaticAbility = false;
    QString addReplacementEffectRaw;
    QString addReplacementEffectsRaw;
    bool hasAffected = false;
    QString affectedRaw;
    QString affected;
    bool hasAffectedDefined = false;
    QString affectedDefined;
    bool characteristicDefining = false;
    bool hasEffectZone = false;
    bool hasExcludeZone = false;
    QString execute;
    bool hasGoad = false;
    bool hasRemoveAllAbilities = false;
    bool hasSetColor = false;
    bool setPowerOk = false;
    int setPower = 0;
    bool setToughnessOk = false;
    int setToughness = 0;
    QString subAbility;

    static RulesSupportSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        RulesSupportSpec spec;
        spec.noRegen = saysTrue(ability.param(QStringLiteral("NoRegen")));
        spec.hasAddColor = ability.has(QStringLiteral("AddColor"));
        spec.addColorRaw = ability.param(QStringLiteral("AddColor"));
        spec.hasAddHiddenKeyword = ability.has(QStringLiteral("AddHiddenKeyword"));
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.addReplacementEffectRaw = ability.param(QStringLiteral("AddReplacementEffect"));
        spec.addReplacementEffectsRaw = ability.param(QStringLiteral("AddReplacementEffects"));
        spec.hasAffected = ability.has(QStringLiteral("Affected"));
        spec.affectedRaw = ability.param(QStringLiteral("Affected"));
        spec.affected = spec.affectedRaw.trimmed();
        spec.hasAffectedDefined = ability.has(QStringLiteral("AffectedDefined"));
        spec.affectedDefined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
        spec.characteristicDefining = saysTrue(ability.param(QStringLiteral("CharacteristicDefining")));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasExcludeZone = ability.has(QStringLiteral("ExcludeZone"));
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.hasGoad = ability.has(QStringLiteral("Goad"));
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        spec.hasSetColor = ability.has(QStringLiteral("SetColor"));
        spec.setPower = ability.param(QStringLiteral("SetPower")).trimmed().toInt(&spec.setPowerOk);
        spec.setToughness = ability.param(QStringLiteral("SetToughness")).trimmed().toInt(&spec.setToughnessOk);
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        return spec;
    }

    static std::shared_ptr<const RulesSupportSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<RulesSupportSpec>(ability, &RulesSupportSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RULES_SUPPORT_SPEC_H
