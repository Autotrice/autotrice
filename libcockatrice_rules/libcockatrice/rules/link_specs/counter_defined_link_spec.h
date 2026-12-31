// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COUNTER_DEFINED_LINK_SPEC_H
#define COCKATRICE_RULES_COUNTER_DEFINED_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the counter defined code reads from a link. Each has its absent-param default: an empty string, or false.
class CounterDefinedLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAdapt() const
    {
        return link.has(QStringLiteral("Adapt"));
    }

    [[nodiscard]] QString allCounterTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllCounterTypes"), fallback);
    }

    [[nodiscard]] QString allCounters(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllCounters"), fallback);
    }

    [[nodiscard]] bool hasBolster() const
    {
        return link.has(QStringLiteral("Bolster"));
    }

    [[nodiscard]] bool hasChoiceAmount() const
    {
        return link.has(QStringLiteral("ChoiceAmount"));
    }

    [[nodiscard]] QString choiceOptional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceOptional"), fallback);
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

    [[nodiscard]] bool hasChooser() const
    {
        return link.has(QStringLiteral("Chooser"));
    }

    [[nodiscard]] bool hasCounterNum() const
    {
        return link.has(QStringLiteral("CounterNum"));
    }

    [[nodiscard]] QString counterNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNum"), fallback);
    }

    [[nodiscard]] bool hasCounterNumPerDefined() const
    {
        return link.has(QStringLiteral("CounterNumPerDefined"));
    }

    [[nodiscard]] QString counterNumPerDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNumPerDefined"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] bool hasCounterType2() const
    {
        return link.has(QStringLiteral("CounterType2"));
    }

    [[nodiscard]] QString counterType2(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType2"), fallback);
    }

    [[nodiscard]] bool hasCounterTypePerDefined() const
    {
        return link.has(QStringLiteral("CounterTypePerDefined"));
    }

    [[nodiscard]] QString counterTypePerDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterTypePerDefined"), fallback);
    }

    [[nodiscard]] bool hasCounterTypes() const
    {
        return link.has(QStringLiteral("CounterTypes"));
    }

    [[nodiscard]] QString counterTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterTypes"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDividedAsYouChoose() const
    {
        return link.has(QStringLiteral("DividedAsYouChoose"));
    }

    [[nodiscard]] QString dividedUpTo(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DividedUpTo"), fallback);
    }

    [[nodiscard]] bool hasEachExistingCounter() const
    {
        return link.has(QStringLiteral("EachExistingCounter"));
    }

    [[nodiscard]] QString eachExistingCounter(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EachExistingCounter"), fallback);
    }

    [[nodiscard]] bool hasEachFromSource() const
    {
        return link.has(QStringLiteral("EachFromSource"));
    }

    [[nodiscard]] QString eachFromSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EachFromSource"), fallback);
    }

    [[nodiscard]] QString forColor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForColor"), fallback);
    }

    [[nodiscard]] bool hasMaxFromEffect() const
    {
        return link.has(QStringLiteral("MaxFromEffect"));
    }

    [[nodiscard]] bool hasMinChoiceAmount() const
    {
        return link.has(QStringLiteral("MinChoiceAmount"));
    }

    [[nodiscard]] QString minChoiceAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MinChoiceAmount"), fallback);
    }

    [[nodiscard]] bool hasMonstrosity() const
    {
        return link.has(QStringLiteral("Monstrosity"));
    }

    [[nodiscard]] bool hasRandomType() const
    {
        return link.has(QStringLiteral("RandomType"));
    }

    [[nodiscard]] bool hasRememberAmount() const
    {
        return link.has(QStringLiteral("RememberAmount"));
    }

    [[nodiscard]] QString rememberAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAmount"), fallback);
    }

    [[nodiscard]] bool hasRememberCards() const
    {
        return link.has(QStringLiteral("RememberCards"));
    }

    [[nodiscard]] QString rememberCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCards"), fallback);
    }

    [[nodiscard]] bool hasRememberCostMana() const
    {
        return link.has(QStringLiteral("RememberCostMana"));
    }

    [[nodiscard]] QString rememberCostMana(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCostMana"), fallback);
    }

    [[nodiscard]] bool hasRememberPut() const
    {
        return link.has(QStringLiteral("RememberPut"));
    }

    [[nodiscard]] QString rememberPut(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberPut"), fallback);
    }

    [[nodiscard]] bool hasRemovePhase() const
    {
        return link.has(QStringLiteral("RemovePhase"));
    }

    [[nodiscard]] QString removePhase(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RemovePhase"), fallback);
    }

    [[nodiscard]] bool hasSpecifyCounter() const
    {
        return link.has(QStringLiteral("SpecifyCounter"));
    }

    [[nodiscard]] QString subtract(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Subtract"), fallback);
    }

    [[nodiscard]] bool hasTriggeredCounterMap() const
    {
        return link.has(QStringLiteral("TriggeredCounterMap"));
    }

    [[nodiscard]] QString typeList(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TypeList"), fallback);
    }

    [[nodiscard]] bool hasUpTo() const
    {
        return link.has(QStringLiteral("UpTo"));
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidCards2() const
    {
        return link.has(QStringLiteral("ValidCards2"));
    }

    [[nodiscard]] QString validCards2(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards2"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] QString validZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidZone"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COUNTER_DEFINED_LINK_SPEC_H
