// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RULES_SUPPORT_LINK_SPEC_H
#define COCKATRICE_RULES_RULES_SUPPORT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the rules support code reads from a link. Each has its absent-param default: an empty string, or false.
class RulesSupportLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString noRegen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoRegen"), fallback);
    }

    [[nodiscard]] bool hasAddColor() const
    {
        return link.has(QStringLiteral("AddColor"));
    }

    [[nodiscard]] QString addColor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddColor"), fallback);
    }

    [[nodiscard]] bool hasAddHiddenKeyword() const
    {
        return link.has(QStringLiteral("AddHiddenKeyword"));
    }

    [[nodiscard]] bool hasAddKeyword() const
    {
        return link.has(QStringLiteral("AddKeyword"));
    }

    [[nodiscard]] bool hasAddStaticAbility() const
    {
        return link.has(QStringLiteral("AddStaticAbility"));
    }

    [[nodiscard]] bool hasAffected() const
    {
        return link.has(QStringLiteral("Affected"));
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] bool hasAffectedDefined() const
    {
        return link.has(QStringLiteral("AffectedDefined"));
    }

    [[nodiscard]] QString affectedDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AffectedDefined"), fallback);
    }

    [[nodiscard]] QString characteristicDefining(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CharacteristicDefining"), fallback);
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] bool hasExcludeZone() const
    {
        return link.has(QStringLiteral("ExcludeZone"));
    }

    [[nodiscard]] bool hasGoad() const
    {
        return link.has(QStringLiteral("Goad"));
    }

    [[nodiscard]] bool hasRemoveAllAbilities() const
    {
        return link.has(QStringLiteral("RemoveAllAbilities"));
    }

    [[nodiscard]] bool hasSetColor() const
    {
        return link.has(QStringLiteral("SetColor"));
    }

    [[nodiscard]] QString setPower(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SetPower"), fallback);
    }

    [[nodiscard]] QString setToughness(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SetToughness"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RULES_SUPPORT_LINK_SPEC_H
