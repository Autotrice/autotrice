// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PLAY_PERMISSIONS_LINK_SPEC_H
#define COCKATRICE_RULES_PLAY_PERMISSIONS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the play permissions code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class PlayPermissionsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddKeyword() const
    {
        return link.has(QStringLiteral("AddKeyword"));
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString description(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Description"), fallback);
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] bool hasMayPlay() const
    {
        return link.has(QStringLiteral("MayPlay"));
    }

    [[nodiscard]] bool hasMayPlayPlayer() const
    {
        return link.has(QStringLiteral("MayPlayPlayer"));
    }

    [[nodiscard]] bool hasMayPlayWithFlash() const
    {
        return link.has(QStringLiteral("MayPlayWithFlash"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PLAY_PERMISSIONS_LINK_SPEC_H
