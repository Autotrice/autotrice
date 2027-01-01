// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EVAL_CACHE_LINK_SPEC_H
#define COCKATRICE_RULES_EVAL_CACHE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the eval cache code reads from a script line. Each has its absent-param default: an empty string, or false.
class EvalCacheLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddColor() const
    {
        return link.has(QStringLiteral("AddColor"));
    }

    [[nodiscard]] bool hasAddReplacementEffect() const
    {
        return link.has(QStringLiteral("AddReplacementEffect"));
    }

    [[nodiscard]] bool hasAddReplacementEffects() const
    {
        return link.has(QStringLiteral("AddReplacementEffects"));
    }

    [[nodiscard]] bool hasAddStaticAbility() const
    {
        return link.has(QStringLiteral("AddStaticAbility"));
    }

    [[nodiscard]] bool hasAddTrigger() const
    {
        return link.has(QStringLiteral("AddTrigger"));
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] bool hasGainsAbilitiesOf() const
    {
        return link.has(QStringLiteral("GainsAbilitiesOf"));
    }

    [[nodiscard]] bool hasGainsAbilitiesOfDefined() const
    {
        return link.has(QStringLiteral("GainsAbilitiesOfDefined"));
    }

    [[nodiscard]] bool hasGainsTriggerAbsOf() const
    {
        return link.has(QStringLiteral("GainsTriggerAbsOf"));
    }

    [[nodiscard]] bool hasRemoveAllAbilities() const
    {
        return link.has(QStringLiteral("RemoveAllAbilities"));
    }

    [[nodiscard]] bool hasRemoveKeyword() const
    {
        return link.has(QStringLiteral("RemoveKeyword"));
    }

    [[nodiscard]] bool hasSetColor() const
    {
        return link.has(QStringLiteral("SetColor"));
    }

    [[nodiscard]] bool hasSetName() const
    {
        return link.has(QStringLiteral("SetName"));
    }

    [[nodiscard]] bool hasStation() const
    {
        return link.has(QStringLiteral("Station"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EVAL_CACHE_LINK_SPEC_H
