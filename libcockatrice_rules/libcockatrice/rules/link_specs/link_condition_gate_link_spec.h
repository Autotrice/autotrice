// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_CONDITION_GATE_LINK_SPEC_H
#define COCKATRICE_RULES_LINK_CONDITION_GATE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the link condition gate code reads from a link. Each has its absent-param default: an empty string, or
/// false.
class LinkConditionGateLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString conditionDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionDefined"), fallback);
    }

    [[nodiscard]] QString conditionNotPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionNotPresent"), fallback);
    }

    [[nodiscard]] bool hasConditionPresent() const
    {
        return link.has(QStringLiteral("ConditionPresent"));
    }

    [[nodiscard]] QString conditionPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent"), fallback);
    }

    [[nodiscard]] QString conditionPresent2(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent2"), fallback);
    }

    [[nodiscard]] bool hasIsPresent() const
    {
        return link.has(QStringLiteral("IsPresent"));
    }

    [[nodiscard]] QString isPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("IsPresent"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString imprintRevealed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintRevealed"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LINK_CONDITION_GATE_LINK_SPEC_H
