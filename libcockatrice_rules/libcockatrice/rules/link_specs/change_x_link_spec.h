// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHANGE_X_LINK_SPEC_H
#define COCKATRICE_RULES_CHANGE_X_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the change x code reads from a link. Each has its absent-param default: an empty string, or false.
class ChangeXLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString value(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Value"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CHANGE_X_LINK_SPEC_H
