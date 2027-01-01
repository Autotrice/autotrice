// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHANGE_SPEED_LINK_SPEC_H
#define COCKATRICE_RULES_CHANGE_SPEED_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the change speed code reads from a link. Each has its absent-param default: an empty string, or false.
class ChangeSpeedLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CHANGE_SPEED_LINK_SPEC_H
