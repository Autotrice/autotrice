// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SEEK_LINK_SPEC_H
#define COCKATRICE_RULES_SEEK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the seek code reads from a link. Each has its absent-param default: an empty string, or false.
class SeekLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDefinedCards() const
    {
        return link.has(QStringLiteral("DefinedCards"));
    }

    [[nodiscard]] QString definedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedCards"), fallback);
    }

    [[nodiscard]] QString rememberFound(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberFound"), fallback);
    }

    [[nodiscard]] bool hasType() const
    {
        return link.has(QStringLiteral("Type"));
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }

    [[nodiscard]] bool hasTypes() const
    {
        return link.has(QStringLiteral("Types"));
    }

    [[nodiscard]] QString types(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Types"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_SEEK_LINK_SPEC_H
