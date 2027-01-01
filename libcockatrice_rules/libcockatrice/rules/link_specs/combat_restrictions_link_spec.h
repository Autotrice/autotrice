// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMBAT_RESTRICTIONS_LINK_SPEC_H
#define COCKATRICE_RULES_COMBAT_RESTRICTIONS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the combat restrictions code reads from a script line. Each has its absent-param default: an empty string,
/// or false.
class CombatRestrictionsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddStaticAbility() const
    {
        return link.has(QStringLiteral("AddStaticAbility"));
    }

    [[nodiscard]] bool hasGoad() const
    {
        return link.has(QStringLiteral("Goad"));
    }

    [[nodiscard]] bool hasMustAttack() const
    {
        return link.has(QStringLiteral("MustAttack"));
    }

    [[nodiscard]] bool hasSecondary() const
    {
        return link.has(QStringLiteral("Secondary"));
    }

    [[nodiscard]] QString validBlocker(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidBlocker"), fallback);
    }

    [[nodiscard]] QString validKeyword(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidKeyword"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COMBAT_RESTRICTIONS_LINK_SPEC_H
