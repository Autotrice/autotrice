// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_ACTIONS_LINK_SPEC_H
#define COCKATRICE_RULES_CANT_ACTIONS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the cant actions code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class CantActionsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString cantCopy(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CantCopy"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CANT_ACTIONS_LINK_SPEC_H
