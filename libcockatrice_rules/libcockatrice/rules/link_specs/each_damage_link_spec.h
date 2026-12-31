// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EACH_DAMAGE_LINK_SPEC_H
#define COCKATRICE_RULES_EACH_DAMAGE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the each damage code reads from a link. Each has its absent-param default: an empty string, or false.
class EachDamageLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDefinedDamagers() const
    {
        return link.has(QStringLiteral("DefinedDamagers"));
    }

    [[nodiscard]] QString definedDamagers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedDamagers"), fallback);
    }

    [[nodiscard]] bool hasEachToItself() const
    {
        return link.has(QStringLiteral("EachToItself"));
    }

    [[nodiscard]] QString numDmg(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumDmg"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasToEachOther() const
    {
        return link.has(QStringLiteral("ToEachOther"));
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EACH_DAMAGE_LINK_SPEC_H
