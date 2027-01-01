// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMBAT_LINK_SPEC_H
#define COCKATRICE_RULES_COMBAT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the combat code reads from a script line. Each has its absent-param default: an empty string, or false.
class CombatLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasRemoveKeyword() const
    {
        return link.has(QStringLiteral("RemoveKeyword"));
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COMBAT_LINK_SPEC_H
