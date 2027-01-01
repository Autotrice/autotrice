// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RING_TEMPTS_LINK_SPEC_H
#define COCKATRICE_RULES_RING_TEMPTS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the ring tempts code reads from a link. Each has its absent-param default: an empty string, or false.
class RingTemptsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RING_TEMPTS_LINK_SPEC_H
