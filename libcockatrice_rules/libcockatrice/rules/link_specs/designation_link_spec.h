// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DESIGNATION_LINK_SPEC_H
#define COCKATRICE_RULES_DESIGNATION_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the designation code reads from a link. Each has its absent-param default: an empty string, or false.
class DesignationLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString undercity(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Undercity"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString nextRoom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NextRoom"), fallback);
    }

    [[nodiscard]] QString roomName(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RoomName"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DESIGNATION_LINK_SPEC_H
