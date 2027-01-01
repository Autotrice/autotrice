// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MANIFEST_LINK_SPEC_H
#define COCKATRICE_RULES_MANIFEST_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the manifest code reads from a link. Each has its absent-param default: an empty string, or false.
class ManifestLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }

    [[nodiscard]] bool hasChoiceZone() const
    {
        return link.has(QStringLiteral("ChoiceZone"));
    }

    [[nodiscard]] QString choiceZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceZone"), fallback);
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

    [[nodiscard]] bool hasDefinedPlayer() const
    {
        return link.has(QStringLiteral("DefinedPlayer"));
    }

    [[nodiscard]] QString definedPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedPlayer"), fallback);
    }

    [[nodiscard]] QString rememberCloaked(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCloaked"), fallback);
    }

    [[nodiscard]] QString rememberManifested(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberManifested"), fallback);
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] QString tapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapped"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MANIFEST_LINK_SPEC_H
