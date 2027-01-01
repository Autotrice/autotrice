// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DRAW_LINK_SPEC_H
#define COCKATRICE_RULES_DRAW_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the draw code reads from a link. Each has its absent-param default: an empty string, or false.
class DrawLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString optionalDecider(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OptionalDecider"), fallback);
    }

    [[nodiscard]] bool hasRememberDrawn() const
    {
        return link.has(QStringLiteral("RememberDrawn"));
    }

    [[nodiscard]] QString upto(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Upto"), fallback);
    }

    [[nodiscard]] bool hasReveal() const
    {
        return link.has(QStringLiteral("Reveal"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DRAW_LINK_SPEC_H
