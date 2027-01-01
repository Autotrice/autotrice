// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COUNTER_SPELL_LINK_SPEC_H
#define COCKATRICE_RULES_COUNTER_SPELL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the counter spell code reads from a link. Each has its absent-param default: an empty string, or false.
class CounterSpellLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasDestination() const
    {
        return link.has(QStringLiteral("Destination"));
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString libraryPosition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LibraryPosition"), fallback);
    }

    [[nodiscard]] QString rememberCountered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCountered"), fallback);
    }

    [[nodiscard]] QString rememberCounteredCMC(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCounteredCMC"), fallback);
    }

    [[nodiscard]] QString rememberCounteredSA(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCounteredSA"), fallback);
    }

    [[nodiscard]] QString rememberForCounter(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberForCounter"), fallback);
    }

    [[nodiscard]] QString rememberSplicedOntoCounteredSpell(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberSplicedOntoCounteredSpell"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COUNTER_SPELL_LINK_SPEC_H
