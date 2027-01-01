// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ABILITIES_LINK_SPEC_H
#define COCKATRICE_RULES_ABILITIES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the abilities code reads from a script line. Each has its absent-param default: an empty string, or false.
class AbilitiesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasActivationGameTypes() const
    {
        return link.has(QStringLiteral("ActivationGameTypes"));
    }

    [[nodiscard]] QString activationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActivationZone"), fallback);
    }

    [[nodiscard]] QString additionalActivationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AdditionalActivationZone"), fallback);
    }

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString crewPower(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CrewPower"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ABILITIES_LINK_SPEC_H
