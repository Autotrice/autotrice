// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TAP_UNTAP_ALL_LINK_SPEC_H
#define COCKATRICE_RULES_TAP_UNTAP_ALL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the tap untap all code reads from a link. Each has its absent-param default: an empty string, or false.
class TapUntapAllLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TAP_UNTAP_ALL_LINK_SPEC_H
