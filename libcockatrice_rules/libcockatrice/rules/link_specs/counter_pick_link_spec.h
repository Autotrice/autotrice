// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COUNTER_PICK_LINK_SPEC_H
#define COCKATRICE_RULES_COUNTER_PICK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the counter pick code reads from a link. Each has its absent-param default: an empty string, or false.
class CounterPickLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasChoiceAmount() const
    {
        return link.has(QStringLiteral("ChoiceAmount"));
    }

    [[nodiscard]] QString choiceOptional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceOptional"), fallback);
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

    [[nodiscard]] QString counterNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNum"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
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

    [[nodiscard]] QString eachExistingCounter(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EachExistingCounter"), fallback);
    }

    [[nodiscard]] QString minChoiceAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MinChoiceAmount"), fallback);
    }

    [[nodiscard]] QString nonZero(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NonZero"), fallback);
    }

    [[nodiscard]] QString rememberAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAmount"), fallback);
    }

    [[nodiscard]] QString rememberPut(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberPut"), fallback);
    }

    [[nodiscard]] QString rememberRemoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRemoved"), fallback);
    }

    [[nodiscard]] QString rememberRemovedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRemovedCards"), fallback);
    }

    [[nodiscard]] bool hasSource() const
    {
        return link.has(QStringLiteral("Source"));
    }

    [[nodiscard]] QString source(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Source"), fallback);
    }

    [[nodiscard]] QString targetMax(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMax"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] QString targetsWithSameController(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsWithSameController"), fallback);
    }

    [[nodiscard]] QString upTo(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UpTo"), fallback);
    }

    [[nodiscard]] bool hasValidDefined() const
    {
        return link.has(QStringLiteral("ValidDefined"));
    }

    [[nodiscard]] QString validDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidDefined"), fallback);
    }

    [[nodiscard]] bool hasValidSource() const
    {
        return link.has(QStringLiteral("ValidSource"));
    }

    [[nodiscard]] QString validSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSource"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COUNTER_PICK_LINK_SPEC_H
