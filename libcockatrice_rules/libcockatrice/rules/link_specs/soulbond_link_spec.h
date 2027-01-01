// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SOULBOND_LINK_SPEC_H
#define COCKATRICE_RULES_SOULBOND_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the soulbond code reads from a link. Each has its absent-param default: an empty string, or false.
class SoulbondLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString pair(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Pair"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_SOULBOND_LINK_SPEC_H
