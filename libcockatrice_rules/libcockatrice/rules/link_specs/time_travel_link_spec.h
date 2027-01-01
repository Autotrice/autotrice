// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TIME_TRAVEL_LINK_SPEC_H
#define COCKATRICE_RULES_TIME_TRAVEL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the time travel code reads from a link. Each has its absent-param default: an empty string, or false.
class TimeTravelLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TIME_TRAVEL_LINK_SPEC_H
