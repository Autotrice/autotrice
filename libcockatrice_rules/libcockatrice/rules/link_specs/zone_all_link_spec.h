// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ZONE_ALL_LINK_SPEC_H
#define COCKATRICE_RULES_ZONE_ALL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the zone all code reads from a link. Each has its absent-param default: an empty string, or false.
class ZoneAllLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAtEOT() const
    {
        return link.has(QStringLiteral("AtEOT"));
    }

    [[nodiscard]] QString atEOT(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtEOT"), fallback);
    }

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] QString controller(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Controller"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString definedPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedPlayer"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] QString forgetChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetChanged"), fallback);
    }

    [[nodiscard]] QString forgetOtherRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherRemembered"), fallback);
    }

    [[nodiscard]] QString imprint(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Imprint"), fallback);
    }

    [[nodiscard]] QString imprintSacrificed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintSacrificed"), fallback);
    }

    [[nodiscard]] bool hasLibraryPosition() const
    {
        return link.has(QStringLiteral("LibraryPosition"));
    }

    [[nodiscard]] QString libraryPosition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LibraryPosition"), fallback);
    }

    [[nodiscard]] QString noShuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoShuffle"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] bool hasRandomOrder() const
    {
        return link.has(QStringLiteral("RandomOrder"));
    }

    [[nodiscard]] QString randomOrder(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomOrder"), fallback);
    }

    [[nodiscard]] bool hasRememberChanged() const
    {
        return link.has(QStringLiteral("RememberChanged"));
    }

    [[nodiscard]] QString rememberChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChanged"), fallback);
    }

    [[nodiscard]] QString rememberLKI(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberLKI"), fallback);
    }

    [[nodiscard]] bool hasReorder() const
    {
        return link.has(QStringLiteral("Reorder"));
    }

    [[nodiscard]] bool hasShuffle() const
    {
        return link.has(QStringLiteral("Shuffle"));
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasUseAllOriginZones() const
    {
        return link.has(QStringLiteral("UseAllOriginZones"));
    }

    [[nodiscard]] QString useAllOriginZones(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UseAllOriginZones"), fallback);
    }

    [[nodiscard]] QString valid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Valid"), fallback);
    }

    [[nodiscard]] bool hasValidCards() const
    {
        return link.has(QStringLiteral("ValidCards"));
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

    [[nodiscard]] QString validZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidZone"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ZONE_ALL_LINK_SPEC_H
