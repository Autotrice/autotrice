// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_IMMEDIATE_TRIGGER_LINK_SPEC_H
#define COCKATRICE_RULES_IMMEDIATE_TRIGGER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the immediate trigger code reads from a link. Each has its absent-param default: an empty string, or false.
class ImmediateTriggerLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasConditionCompare() const
    {
        return link.has(QStringLiteral("ConditionCompare"));
    }

    [[nodiscard]] QString conditionCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionCompare"), fallback);
    }

    [[nodiscard]] bool hasConditionDefined() const
    {
        return link.has(QStringLiteral("ConditionDefined"));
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

    [[nodiscard]] bool hasConditionZone() const
    {
        return link.has(QStringLiteral("ConditionZone"));
    }

    [[nodiscard]] QString conditionZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionZone"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] bool hasIsPresent() const
    {
        return link.has(QStringLiteral("IsPresent"));
    }

    [[nodiscard]] QString isPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("IsPresent"), fallback);
    }

    [[nodiscard]] QString presentCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PresentCompare"), fallback);
    }

    [[nodiscard]] QString presentDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PresentDefined"), fallback);
    }

    [[nodiscard]] QString presentZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PresentZone"), fallback);
    }

    [[nodiscard]] QString rememberDiscarded(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscarded"), fallback);
    }

    [[nodiscard]] QString rememberEach(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberEach"), fallback);
    }

    [[nodiscard]] QString rememberObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberObjects"), fallback);
    }

    [[nodiscard]] QString rememberSVarAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberSVarAmount"), fallback);
    }

    [[nodiscard]] QString triggerAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TriggerAmount"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_IMMEDIATE_TRIGGER_LINK_SPEC_H
