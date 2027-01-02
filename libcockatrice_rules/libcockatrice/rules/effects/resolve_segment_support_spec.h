// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SUPPORT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SUPPORT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the segment-analysis link keys read by `resolve_segment_support.cpp`.
struct ResolveSegmentSupportSpec
{
    bool hasChangeType = false;
    QString changeTypeRaw;
    QString damageSource;
    bool hasDefined = false;
    QString defined;
    QString destinationRaw;
    QString destination;
    bool noShuffle = false;
    QString originRaw;
    QString origin;
    bool hasReorder = false;
    bool hasRepeatTypesFrom = false;
    QString shuffle;
    bool hasValidTgts = false;
    QString affected;
    bool characteristicDefining = false;
    QString choicesRaw;
    bool hasConniveStage = false;
    bool hasDefinedPlayer = false;
    QString execute;
    bool hasOptionalDecider = false;
    bool hasRepeatPlayers = false;
    QString repeatSubAbility;
    bool hasSetPower = false;
    bool hasSetToughness = false;
    QString subAbility;
    QString tokenRemembered;
    bool hasUnlessCost = false;
    QString unlessPayer;

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    static ResolveSegmentSupportSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ResolveSegmentSupportSpec spec;
        spec.hasChangeType = ability.has(QStringLiteral("ChangeType"));
        spec.changeTypeRaw = ability.param(QStringLiteral("ChangeType"));
        spec.damageSource = ability.param(QStringLiteral("DamageSource")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.destinationRaw = ability.param(QStringLiteral("Destination"));
        spec.destination = spec.destinationRaw.trimmed();
        spec.noShuffle = saysTrue(ability.param(QStringLiteral("NoShuffle")));
        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.origin = spec.originRaw.trimmed();
        spec.hasReorder = ability.has(QStringLiteral("Reorder"));
        spec.hasRepeatTypesFrom = ability.has(QStringLiteral("RepeatTypesFrom"));
        spec.shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.affected = ability.param(QStringLiteral("Affected")).trimmed();
        spec.characteristicDefining = saysTrue(ability.param(QStringLiteral("CharacteristicDefining")));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.hasConniveStage = ability.has(QStringLiteral("ConniveStage"));
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.hasOptionalDecider = ability.has(QStringLiteral("OptionalDecider"));
        spec.hasRepeatPlayers = ability.has(QStringLiteral("RepeatPlayers"));
        spec.repeatSubAbility = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
        spec.hasSetPower = ability.has(QStringLiteral("SetPower"));
        spec.hasSetToughness = ability.has(QStringLiteral("SetToughness"));
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.tokenRemembered = ability.param(QStringLiteral("TokenRemembered")).trimmed();
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.unlessPayer = ability.param(QStringLiteral("UnlessPayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const ResolveSegmentSupportSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ResolveSegmentSupportSpec>(ability, &ResolveSegmentSupportSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SUPPORT_SPEC_H
