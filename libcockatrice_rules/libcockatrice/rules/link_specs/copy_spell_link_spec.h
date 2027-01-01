// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COPY_SPELL_LINK_SPEC_H
#define COCKATRICE_RULES_COPY_SPELL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the copy spell code reads from a script line. Each has its absent-param default: an empty string, or false.
class CopySpellLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COPY_SPELL_LINK_SPEC_H
