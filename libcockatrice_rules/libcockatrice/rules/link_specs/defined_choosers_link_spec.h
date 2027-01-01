// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DEFINED_CHOOSERS_LINK_SPEC_H
#define COCKATRICE_RULES_DEFINED_CHOOSERS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the defined choosers code reads from a link. Each has its absent-param default: an empty string, or false.
class DefinedChoosersLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString chooser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Chooser"), fallback);
    }

    [[nodiscard]] QString definedPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedPlayer"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DEFINED_CHOOSERS_LINK_SPEC_H
