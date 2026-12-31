// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RESOLVE_TARGETS_LINK_SPEC_H
#define COCKATRICE_RULES_RESOLVE_TARGETS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the resolve targets code reads from a link. Each has its absent-param default: an empty string, or false.
class ResolveTargetsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDividedAsYouChoose() const
    {
        return link.has(QStringLiteral("DividedAsYouChoose"));
    }

    [[nodiscard]] QString rememberObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberObjects"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] QString stackDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StackDescription"), fallback);
    }

    [[nodiscard]] QString targetMax(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMax"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasTargetType() const
    {
        return link.has(QStringLiteral("TargetType"));
    }

    [[nodiscard]] QString targetType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetType"), fallback);
    }

    [[nodiscard]] QString targetUnique(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetUnique"), fallback);
    }

    [[nodiscard]] bool hasTargetValidTargeting() const
    {
        return link.has(QStringLiteral("TargetValidTargeting"));
    }

    [[nodiscard]] QString targetValidTargeting(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetValidTargeting"), fallback);
    }

    [[nodiscard]] QString targetsForEachPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsForEachPlayer"), fallback);
    }

    [[nodiscard]] bool hasTargetsWithControllerProperty() const
    {
        return link.has(QStringLiteral("TargetsWithControllerProperty"));
    }

    [[nodiscard]] QString targetsWithControllerProperty(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithControllerProperty"), fallback);
    }

    [[nodiscard]] bool hasTargetsWithDefinedController() const
    {
        return link.has(QStringLiteral("TargetsWithDefinedController"));
    }

    [[nodiscard]] QString targetsWithDefinedController(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithDefinedController"), fallback);
    }

    [[nodiscard]] QString targetsWithDifferentControllers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithDifferentControllers"), fallback);
    }

    [[nodiscard]] QString targetsWithEqualToughness(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithEqualToughness"), fallback);
    }

    [[nodiscard]] QString targetsWithSameController(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithSameController"), fallback);
    }

    [[nodiscard]] QString targetsWithSameCreatureType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithSameCreatureType"), fallback);
    }

    [[nodiscard]] QString targetsWithoutSameCreatureType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithoutSameCreatureType"), fallback);
    }

    [[nodiscard]] QString tgtPrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtPrompt"), fallback);
    }

    [[nodiscard]] QString thisDefinedAndTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ThisDefinedAndTgts"), fallback);
    }

    [[nodiscard]] bool hasValidAfterStack() const
    {
        return link.has(QStringLiteral("ValidAfterStack"));
    }

    [[nodiscard]] QString validAfterStack(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidAfterStack"), fallback);
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] QString canRepeatModes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CanRepeatModes"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RESOLVE_TARGETS_LINK_SPEC_H
