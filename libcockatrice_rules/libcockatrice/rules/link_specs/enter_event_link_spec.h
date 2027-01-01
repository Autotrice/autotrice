// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ENTER_EVENT_LINK_SPEC_H
#define COCKATRICE_RULES_ENTER_EVENT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the enter event code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class EnterEventLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddColor() const
    {
        return link.has(QStringLiteral("AddColor"));
    }

    [[nodiscard]] QString addColor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddColor"), fallback);
    }

    [[nodiscard]] bool hasAddKeyword() const
    {
        return link.has(QStringLiteral("AddKeyword"));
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

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString affectedDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AffectedDefined"), fallback);
    }

    [[nodiscard]] QString counterNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNum"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] bool hasRemoveAllAbilities() const
    {
        return link.has(QStringLiteral("RemoveAllAbilities"));
    }

    [[nodiscard]] QString removeAllAbilities(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RemoveAllAbilities"), fallback);
    }

    [[nodiscard]] bool hasRemoveLandTypes() const
    {
        return link.has(QStringLiteral("RemoveLandTypes"));
    }

    [[nodiscard]] bool hasSetColor() const
    {
        return link.has(QStringLiteral("SetColor"));
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ENTER_EVENT_LINK_SPEC_H
