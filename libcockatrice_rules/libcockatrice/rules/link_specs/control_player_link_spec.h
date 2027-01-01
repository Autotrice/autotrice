// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONTROL_PLAYER_LINK_SPEC_H
#define COCKATRICE_RULES_CONTROL_PLAYER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the control player code reads from a link. Each has its absent-param default: an empty string, or false.
class ControlPlayerLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString combat(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Combat"), fallback);
    }

    [[nodiscard]] bool hasController() const
    {
        return link.has(QStringLiteral("Controller"));
    }

    [[nodiscard]] QString controller(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Controller"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CONTROL_PLAYER_LINK_SPEC_H
