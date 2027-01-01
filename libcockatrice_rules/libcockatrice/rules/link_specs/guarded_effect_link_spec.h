// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_GUARDED_EFFECT_LINK_SPEC_H
#define COCKATRICE_RULES_GUARDED_EFFECT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the guarded effect code reads from a link. Each has its absent-param default: an empty string, or false.
class GuardedEffectLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasChangeNum() const
    {
        return link.has(QStringLiteral("ChangeNum"));
    }

    [[nodiscard]] bool hasChangeType() const
    {
        return link.has(QStringLiteral("ChangeType"));
    }

    [[nodiscard]] QString chooseFromList(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChooseFromList"), fallback);
    }

    [[nodiscard]] bool hasChooser() const
    {
        return link.has(QStringLiteral("Chooser"));
    }

    [[nodiscard]] QString clearImprinted(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearImprinted"), fallback);
    }

    [[nodiscard]] bool hasConditionCheckSVar() const
    {
        return link.has(QStringLiteral("ConditionCheckSVar"));
    }

    [[nodiscard]] QString conditionCheckSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionCheckSVar"), fallback);
    }

    [[nodiscard]] QString conditionDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionDefined"), fallback);
    }

    [[nodiscard]] QString conditionPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent"), fallback);
    }

    [[nodiscard]] QString conditionSVarCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionSVarCompare"), fallback);
    }

    [[nodiscard]] QString copyFromChosenName(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CopyFromChosenName"), fallback);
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

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] bool hasHidden() const
    {
        return link.has(QStringLiteral("Hidden"));
    }

    [[nodiscard]] QString mandatory(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mandatory"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }

    [[nodiscard]] QString numDmg(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumDmg"), fallback);
    }

    [[nodiscard]] bool hasOptional() const
    {
        return link.has(QStringLiteral("Optional"));
    }

    [[nodiscard]] bool hasOrOtherConditionSVarCompare() const
    {
        return link.has(QStringLiteral("OrOtherConditionSVarCompare"));
    }

    [[nodiscard]] QString orOtherConditionSVarCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OrOtherConditionSVarCompare"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString randomOrder(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomOrder"), fallback);
    }

    [[nodiscard]] bool hasRememberRemoved() const
    {
        return link.has(QStringLiteral("RememberRemoved"));
    }

    [[nodiscard]] QString rememberSacrificed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberSacrificed"), fallback);
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString clearRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearRemembered"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_GUARDED_EFFECT_LINK_SPEC_H
