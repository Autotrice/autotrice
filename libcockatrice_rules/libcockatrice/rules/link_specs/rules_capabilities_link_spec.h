// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RULES_CAPABILITIES_LINK_SPEC_H
#define COCKATRICE_RULES_RULES_CAPABILITIES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the rules capabilities code reads from a script line. Each has its absent-param default: an empty string,
/// or false.
class RulesCapabilitiesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString activationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActivationZone"), fallback);
    }

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString costDesc(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CostDesc"), fallback);
    }

    [[nodiscard]] QString description(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Description"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] QString stackDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StackDescription"), fallback);
    }

    [[nodiscard]] bool hasTokenScript() const
    {
        return link.has(QStringLiteral("TokenScript"));
    }

    [[nodiscard]] QString tokenScript(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TokenScript"), fallback);
    }

    [[nodiscard]] QString validSA(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSA"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RULES_CAPABILITIES_LINK_SPEC_H
