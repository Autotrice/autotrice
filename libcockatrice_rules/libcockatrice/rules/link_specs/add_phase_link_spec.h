// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ADD_PHASE_LINK_SPEC_H
#define COCKATRICE_RULES_ADD_PHASE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the add phase code reads from a link. Each has its absent-param default: an empty string, or false.
class AddPhaseLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAfterPhase() const
    {
        return link.has(QStringLiteral("AfterPhase"));
    }

    [[nodiscard]] QString afterPhase(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AfterPhase"), fallback);
    }

    [[nodiscard]] QString beforeFirstPostCombatMainEnd(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("BeforeFirstPostCombatMainEnd"), fallback);
    }

    [[nodiscard]] bool hasConditionPhases() const
    {
        return link.has(QStringLiteral("ConditionPhases"));
    }

    [[nodiscard]] QString conditionPhases(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPhases"), fallback);
    }

    [[nodiscard]] bool hasConditionPlayerTurn() const
    {
        return link.has(QStringLiteral("ConditionPlayerTurn"));
    }

    [[nodiscard]] QString conditionPlayerTurn(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPlayerTurn"), fallback);
    }

    [[nodiscard]] QString extraPhase(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExtraPhase"), fallback);
    }

    [[nodiscard]] bool hasExtraPhaseDelayedTrigger() const
    {
        return link.has(QStringLiteral("ExtraPhaseDelayedTrigger"));
    }

    [[nodiscard]] QString extraPhaseDelayedTrigger(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExtraPhaseDelayedTrigger"), fallback);
    }

    [[nodiscard]] QString extraPhaseDelayedTriggerExecute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExtraPhaseDelayedTriggerExecute"), fallback);
    }

    [[nodiscard]] bool hasFollowedBy() const
    {
        return link.has(QStringLiteral("FollowedBy"));
    }

    [[nodiscard]] QString followedBy(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FollowedBy"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ADD_PHASE_LINK_SPEC_H
