// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LOST_ABILITIES_LINK_SPEC_H
#define COCKATRICE_RULES_LOST_ABILITIES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the lost abilities code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class LostAbilitiesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddKeyword() const
    {
        return link.has(QStringLiteral("AddKeyword"));
    }

    [[nodiscard]] bool hasAddStaticAbility() const
    {
        return link.has(QStringLiteral("AddStaticAbility"));
    }

    [[nodiscard]] QString affectedDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AffectedDefined"), fallback);
    }

    [[nodiscard]] bool hasAffectedZone() const
    {
        return link.has(QStringLiteral("AffectedZone"));
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] bool hasRemoveAllAbilities() const
    {
        return link.has(QStringLiteral("RemoveAllAbilities"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LOST_ABILITIES_LINK_SPEC_H
