// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PHASES_LINK_SPEC_H
#define COCKATRICE_RULES_PHASES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the phases code reads from a link. Each has its absent-param default: an empty string, or false.
class PhasesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAllValid() const
    {
        return link.has(QStringLiteral("AllValid"));
    }

    [[nodiscard]] QString allValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllValid"), fallback);
    }

    [[nodiscard]] bool hasAnyNumber() const
    {
        return link.has(QStringLiteral("AnyNumber"));
    }

    [[nodiscard]] QString atEOT(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtEOT"), fallback);
    }

    [[nodiscard]] bool hasConditionActivationLimit() const
    {
        return link.has(QStringLiteral("ConditionActivationLimit"));
    }

    [[nodiscard]] QString conditionActivationLimit(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionActivationLimit"), fallback);
    }

    [[nodiscard]] bool hasConditionPhases() const
    {
        return link.has(QStringLiteral("ConditionPhases"));
    }

    [[nodiscard]] QString conditionPhases(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPhases"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasPhaseInOrOut() const
    {
        return link.has(QStringLiteral("PhaseInOrOut"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PHASES_LINK_SPEC_H
