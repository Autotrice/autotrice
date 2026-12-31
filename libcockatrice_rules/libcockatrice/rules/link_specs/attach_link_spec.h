// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ATTACH_LINK_SPEC_H
#define COCKATRICE_RULES_ATTACH_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the attach code reads from a link. Each has its absent-param default: an empty string, or false.
class AttachLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAttachedTo() const
    {
        return link.has(QStringLiteral("AttachedTo"));
    }

    [[nodiscard]] bool hasChoiceTitle() const
    {
        return link.has(QStringLiteral("ChoiceTitle"));
    }

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] bool hasChoices() const
    {
        return link.has(QStringLiteral("Choices"));
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString move(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Move"), fallback);
    }

    [[nodiscard]] bool hasObject() const
    {
        return link.has(QStringLiteral("Object"));
    }

    [[nodiscard]] QString object(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Object"), fallback);
    }

    [[nodiscard]] bool hasOptionalChoiceUnasked() const
    {
        return link.has(QStringLiteral("OptionalChoiceUnasked"));
    }

    [[nodiscard]] bool hasPlayerChoices() const
    {
        return link.has(QStringLiteral("PlayerChoices"));
    }

    [[nodiscard]] QString playerChoices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PlayerChoices"), fallback);
    }

    [[nodiscard]] QString rememberAttached(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAttached"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] QString tgtZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtZone"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ATTACH_LINK_SPEC_H
