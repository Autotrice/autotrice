// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EXTRA_TURN_LINK_SPEC_H
#define COCKATRICE_RULES_EXTRA_TURN_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the extra turn code reads from a link. Each has its absent-param default: an empty string, or false.
class ExtraTurnLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] bool hasExtraTurnDelayedTrigger() const
    {
        return link.has(QStringLiteral("ExtraTurnDelayedTrigger"));
    }

    [[nodiscard]] QString extraTurnDelayedTrigger(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExtraTurnDelayedTrigger"), fallback);
    }

    [[nodiscard]] bool hasExtraTurnDelayedTriggerExecute() const
    {
        return link.has(QStringLiteral("ExtraTurnDelayedTriggerExecute"));
    }

    [[nodiscard]] QString extraTurnDelayedTriggerExecute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExtraTurnDelayedTriggerExecute"), fallback);
    }

    [[nodiscard]] QString phase(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Phase"), fallback);
    }

    [[nodiscard]] QString skipUntap(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SkipUntap"), fallback);
    }

    [[nodiscard]] QString start(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Start"), fallback);
    }

    [[nodiscard]] QString step(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Step"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EXTRA_TURN_LINK_SPEC_H
