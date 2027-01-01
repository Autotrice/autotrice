// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_AIRBEND_LINK_SPEC_H
#define COCKATRICE_RULES_AIRBEND_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the airbend code reads from a link. Each has its absent-param default: an empty string, or false.
class AirbendLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasTgtZone() const
    {
        return link.has(QStringLiteral("TgtZone"));
    }

    [[nodiscard]] QString tgtZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtZone"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_AIRBEND_LINK_SPEC_H
