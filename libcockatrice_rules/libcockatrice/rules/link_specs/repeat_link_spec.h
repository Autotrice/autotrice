// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REPEAT_LINK_SPEC_H
#define COCKATRICE_RULES_REPEAT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the repeat code reads from a link. Each has its absent-param default: an empty string, or false.
class RepeatLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] bool hasDestinationZone() const
    {
        return link.has(QStringLiteral("DestinationZone"));
    }

    [[nodiscard]] QString destinationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DestinationZone"), fallback);
    }

    [[nodiscard]] bool hasImprint() const
    {
        return link.has(QStringLiteral("Imprint"));
    }

    [[nodiscard]] bool hasMaxRepeat() const
    {
        return link.has(QStringLiteral("MaxRepeat"));
    }

    [[nodiscard]] QString maxRepeat(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MaxRepeat"), fallback);
    }

    [[nodiscard]] bool hasOptional() const
    {
        return link.has(QStringLiteral("Optional"));
    }

    [[nodiscard]] bool hasRememberChanged() const
    {
        return link.has(QStringLiteral("RememberChanged"));
    }

    [[nodiscard]] bool hasRememberDrawn() const
    {
        return link.has(QStringLiteral("RememberDrawn"));
    }

    [[nodiscard]] bool hasRememberMilled() const
    {
        return link.has(QStringLiteral("RememberMilled"));
    }

    [[nodiscard]] bool hasRepeatCheckSVar() const
    {
        return link.has(QStringLiteral("RepeatCheckSVar"));
    }

    [[nodiscard]] bool hasRepeatDefined() const
    {
        return link.has(QStringLiteral("RepeatDefined"));
    }

    [[nodiscard]] bool hasRepeatPresent() const
    {
        return link.has(QStringLiteral("RepeatPresent"));
    }

    [[nodiscard]] QString repeatSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatSubAbility"), fallback);
    }

    [[nodiscard]] QString reveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Reveal"), fallback);
    }

    [[nodiscard]] bool hasStoreSVar() const
    {
        return link.has(QStringLiteral("StoreSVar"));
    }

    [[nodiscard]] QString storeSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StoreSVar"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] bool hasUnlessPayer() const
    {
        return link.has(QStringLiteral("UnlessPayer"));
    }

    [[nodiscard]] bool hasUnlessSwitched() const
    {
        return link.has(QStringLiteral("UnlessSwitched"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString repeatCheckSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatCheckSVar"), fallback);
    }

    [[nodiscard]] QString repeatDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatDefined"), fallback);
    }

    [[nodiscard]] QString repeatPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatPresent"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_REPEAT_LINK_SPEC_H
