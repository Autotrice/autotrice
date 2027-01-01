// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_COUNTER_MILL_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_COUNTER_MILL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support counter mill code reads from a script line. Each has its absent-param default: an empty
/// string, or false.
class EffectSupportCounterMillLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_COUNTER_MILL_LINK_SPEC_H
