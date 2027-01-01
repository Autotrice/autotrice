// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_STATICS_LINK_SPEC_H
#define COCKATRICE_RULES_KEYWORD_STATICS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the keyword statics code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class KeywordStaticsLinkSpec : public LinkSpec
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

    [[nodiscard]] bool hasCantHaveKeyword() const
    {
        return link.has(QStringLiteral("CantHaveKeyword"));
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] QString keywordDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("KeywordDefined"), fallback);
    }

    [[nodiscard]] bool hasRemoveAllAbilities() const
    {
        return link.has(QStringLiteral("RemoveAllAbilities"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_STATICS_LINK_SPEC_H
