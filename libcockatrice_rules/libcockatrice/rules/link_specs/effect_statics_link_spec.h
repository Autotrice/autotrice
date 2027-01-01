// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_STATICS_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_STATICS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect statics code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class EffectStaticsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddReplacementEffect() const
    {
        return link.has(QStringLiteral("AddReplacementEffect"));
    }

    [[nodiscard]] bool hasAddReplacementEffects() const
    {
        return link.has(QStringLiteral("AddReplacementEffects"));
    }

    [[nodiscard]] QString description(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Description"), fallback);
    }

    [[nodiscard]] QString triggerDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TriggerDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_STATICS_LINK_SPEC_H
