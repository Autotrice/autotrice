// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_STATIC_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_STATIC_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect static code reads from a link. Each has its absent-param default: an empty string, or false.
class EffectStaticLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAbilities() const
    {
        return link.has(QStringLiteral("Abilities"));
    }

    [[nodiscard]] QString abilities(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Abilities"), fallback);
    }

    [[nodiscard]] bool hasAtEOT() const
    {
        return link.has(QStringLiteral("AtEOT"));
    }

    [[nodiscard]] QString atEOT(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtEOT"), fallback);
    }

    [[nodiscard]] bool hasBoon() const
    {
        return link.has(QStringLiteral("Boon"));
    }

    [[nodiscard]] QString boon(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Boon"), fallback);
    }

    [[nodiscard]] QString conditionCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionCompare"), fallback);
    }

    [[nodiscard]] QString conditionDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionDefined"), fallback);
    }

    [[nodiscard]] bool hasConditionPresent() const
    {
        return link.has(QStringLiteral("ConditionPresent"));
    }

    [[nodiscard]] QString conditionPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent"), fallback);
    }

    [[nodiscard]] QString conditionZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionZone"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDelayedTriggerDefinedPlayer() const
    {
        return link.has(QStringLiteral("DelayedTriggerDefinedPlayer"));
    }

    [[nodiscard]] QString delayedTriggerDefinedPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DelayedTriggerDefinedPlayer"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] bool hasDuration() const
    {
        return link.has(QStringLiteral("Duration"));
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] bool hasEffectOwner() const
    {
        return link.has(QStringLiteral("EffectOwner"));
    }

    [[nodiscard]] QString effectOwner(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EffectOwner"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] bool hasExileOnLost() const
    {
        return link.has(QStringLiteral("ExileOnLost"));
    }

    [[nodiscard]] QString exileOnLost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExileOnLost"), fallback);
    }

    [[nodiscard]] bool hasExileOnMoved() const
    {
        return link.has(QStringLiteral("ExileOnMoved"));
    }

    [[nodiscard]] QString exileOnMoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExileOnMoved"), fallback);
    }

    [[nodiscard]] bool hasForgetCounter() const
    {
        return link.has(QStringLiteral("ForgetCounter"));
    }

    [[nodiscard]] QString forgetCounter(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetCounter"), fallback);
    }

    [[nodiscard]] bool hasForgetOnCast() const
    {
        return link.has(QStringLiteral("ForgetOnCast"));
    }

    [[nodiscard]] QString forgetOnCast(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOnCast"), fallback);
    }

    [[nodiscard]] bool hasForgetOnMoved() const
    {
        return link.has(QStringLiteral("ForgetOnMoved"));
    }

    [[nodiscard]] QString forgetOnMoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOnMoved"), fallback);
    }

    [[nodiscard]] bool hasForgetOnPhasedIn() const
    {
        return link.has(QStringLiteral("ForgetOnPhasedIn"));
    }

    [[nodiscard]] QString forgetOnPhasedIn(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOnPhasedIn"), fallback);
    }

    [[nodiscard]] bool hasImprintCards() const
    {
        return link.has(QStringLiteral("ImprintCards"));
    }

    [[nodiscard]] QString imprintCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintCards"), fallback);
    }

    [[nodiscard]] bool hasImprintOnHost() const
    {
        return link.has(QStringLiteral("ImprintOnHost"));
    }

    [[nodiscard]] QString imprintOnHost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintOnHost"), fallback);
    }

    [[nodiscard]] QString kw(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("KW"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }

    [[nodiscard]] QString name(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Name"), fallback);
    }

    [[nodiscard]] bool hasOptionalDecider() const
    {
        return link.has(QStringLiteral("OptionalDecider"));
    }

    [[nodiscard]] QString optionalDecider(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OptionalDecider"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString pumpZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PumpZone"), fallback);
    }

    [[nodiscard]] bool hasRememberNumber() const
    {
        return link.has(QStringLiteral("RememberNumber"));
    }

    [[nodiscard]] bool hasRememberObjects() const
    {
        return link.has(QStringLiteral("RememberObjects"));
    }

    [[nodiscard]] QString rememberObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberObjects"), fallback);
    }

    [[nodiscard]] bool hasReplacementEffects() const
    {
        return link.has(QStringLiteral("ReplacementEffects"));
    }

    [[nodiscard]] QString replacementEffects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplacementEffects"), fallback);
    }

    [[nodiscard]] bool hasSetChosenNumber() const
    {
        return link.has(QStringLiteral("SetChosenNumber"));
    }

    [[nodiscard]] QString setChosenNumber(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SetChosenNumber"), fallback);
    }

    [[nodiscard]] bool hasStackable() const
    {
        return link.has(QStringLiteral("Stackable"));
    }

    [[nodiscard]] QString stackable(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Stackable"), fallback);
    }

    [[nodiscard]] bool hasStaticAbilities() const
    {
        return link.has(QStringLiteral("StaticAbilities"));
    }

    [[nodiscard]] QString staticAbilities(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StaticAbilities"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasTargetMax() const
    {
        return link.has(QStringLiteral("TargetMax"));
    }

    [[nodiscard]] bool hasTargetMin() const
    {
        return link.has(QStringLiteral("TargetMin"));
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasTgtZone() const
    {
        return link.has(QStringLiteral("TgtZone"));
    }

    [[nodiscard]] QString tgtZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtZone"), fallback);
    }

    [[nodiscard]] bool hasTriggers() const
    {
        return link.has(QStringLiteral("Triggers"));
    }

    [[nodiscard]] QString triggers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Triggers"), fallback);
    }

    [[nodiscard]] bool hasValidActivatingPlayer() const
    {
        return link.has(QStringLiteral("ValidActivatingPlayer"));
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] bool has__StartsOnTurnOf() const
    {
        return link.has(QStringLiteral("__StartsOnTurnOf"));
    }

    [[nodiscard]] QString __StartsOnTurnOf(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("__StartsOnTurnOf"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_STATIC_LINK_SPEC_H
