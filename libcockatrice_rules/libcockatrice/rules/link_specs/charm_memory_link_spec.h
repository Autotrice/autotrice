// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHARM_MEMORY_LINK_SPEC_H
#define COCKATRICE_RULES_CHARM_MEMORY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the charm memory code reads from a link. Each has its absent-param default: an empty string, or false.
class CharmMemoryLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString ability(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Ability"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }

    [[nodiscard]] QString modes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Modes"), fallback);
    }

    [[nodiscard]] QString restriction(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Restriction"), fallback);
    }

    [[nodiscard]] QString choiceRestriction(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceRestriction"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CHARM_MEMORY_LINK_SPEC_H
