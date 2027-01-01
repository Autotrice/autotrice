// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RIPPLE_LINK_SPEC_H
#define COCKATRICE_RULES_RIPPLE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the ripple code reads from a link. Each has its absent-param default: an empty string, or false.
class RippleLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RIPPLE_LINK_SPEC_H
