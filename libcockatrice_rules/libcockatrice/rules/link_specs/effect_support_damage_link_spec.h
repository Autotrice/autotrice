// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_DAMAGE_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_DAMAGE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support damage code reads from a script line. Each has its absent-param default: an empty
/// string, or false.
class EffectSupportDamageLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString activeZones(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActiveZones"), fallback);
    }

    [[nodiscard]] QString preventionEffect(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PreventionEffect"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_DAMAGE_LINK_SPEC_H
