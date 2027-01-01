// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_BID_LIFE_LINK_SPEC_H
#define COCKATRICE_RULES_BID_LIFE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the bid life code reads from a link. Each has its absent-param default: an empty string, or false.
class BidLifeLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString bidSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("BidSubAbility"), fallback);
    }

    [[nodiscard]] bool hasOtherBidder() const
    {
        return link.has(QStringLiteral("OtherBidder"));
    }

    [[nodiscard]] QString startBidding(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StartBidding"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_BID_LIFE_LINK_SPEC_H
