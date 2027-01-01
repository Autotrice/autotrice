// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MAKE_CARD_LINK_SPEC_H
#define COCKATRICE_RULES_MAKE_CARD_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the make card code reads from a link. Each has its absent-param default: an empty string, or false.
class MakeCardLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString conjure(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Conjure"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString definedName(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedName"), fallback);
    }

    [[nodiscard]] bool hasLibraryPosition() const
    {
        return link.has(QStringLiteral("LibraryPosition"));
    }

    [[nodiscard]] QString libraryPosition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LibraryPosition"), fallback);
    }

    [[nodiscard]] QString name(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Name"), fallback);
    }

    [[nodiscard]] QString rememberDrafted(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDrafted"), fallback);
    }

    [[nodiscard]] QString rememberMade(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberMade"), fallback);
    }

    [[nodiscard]] QString spellbook(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Spellbook"), fallback);
    }

    [[nodiscard]] QString tapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapped"), fallback);
    }

    [[nodiscard]] QString zone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Zone"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MAKE_CARD_LINK_SPEC_H
