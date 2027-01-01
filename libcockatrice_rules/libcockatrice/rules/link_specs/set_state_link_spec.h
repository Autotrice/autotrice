// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SET_STATE_LINK_SPEC_H
#define COCKATRICE_RULES_SET_STATE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the set state code reads from a link. Each has its absent-param default: an empty string, or false.
class SetStateLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] bool hasChoices() const
    {
        return link.has(QStringLiteral("Choices"));
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString secondaryType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SecondaryType"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_SET_STATE_LINK_SPEC_H
