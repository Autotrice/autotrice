// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LIBRARY_SEARCH_LINK_SPEC_H
#define COCKATRICE_RULES_LIBRARY_SEARCH_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the library search code reads from a link. Each has its absent-param default: an empty string, or false.
class LibrarySearchLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasChooser() const
    {
        return link.has(QStringLiteral("Chooser"));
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

    [[nodiscard]] QString falseSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FalseSubAbility"), fallback);
    }

    [[nodiscard]] QString mandatory(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mandatory"), fallback);
    }

    [[nodiscard]] QString noShuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoShuffle"), fallback);
    }

    [[nodiscard]] bool hasOptional() const
    {
        return link.has(QStringLiteral("Optional"));
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString reveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Reveal"), fallback);
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] QString shuffleChangedPile(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ShuffleChangedPile"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] QString trueSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TrueSubAbility"), fallback);
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LIBRARY_SEARCH_LINK_SPEC_H
