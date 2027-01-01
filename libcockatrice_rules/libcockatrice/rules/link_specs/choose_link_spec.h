// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHOOSE_LINK_SPEC_H
#define COCKATRICE_RULES_CHOOSE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the choose code reads from a link. Each has its absent-param default: an empty string, or false.
class ChooseLinkSpec : public LinkSpec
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

    [[nodiscard]] bool hasAtRandom() const
    {
        return link.has(QStringLiteral("AtRandom"));
    }

    [[nodiscard]] QString atRandom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtRandom"), fallback);
    }

    [[nodiscard]] bool hasChangeType() const
    {
        return link.has(QStringLiteral("ChangeType"));
    }

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] bool hasChoiceController() const
    {
        return link.has(QStringLiteral("ChoiceController"));
    }

    [[nodiscard]] QString choiceController(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceController"), fallback);
    }

    [[nodiscard]] bool hasChoiceGreatest() const
    {
        return link.has(QStringLiteral("ChoiceGreatest"));
    }

    [[nodiscard]] QString choiceGreatest(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceGreatest"), fallback);
    }

    [[nodiscard]] QString choiceOwner(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceOwner"), fallback);
    }

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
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

    [[nodiscard]] bool hasChooseAnyNumber() const
    {
        return link.has(QStringLiteral("ChooseAnyNumber"));
    }

    [[nodiscard]] QString chooseAnyNumber(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChooseAnyNumber"), fallback);
    }

    [[nodiscard]] bool hasChooseEach() const
    {
        return link.has(QStringLiteral("ChooseEach"));
    }

    [[nodiscard]] QString chooseEach(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChooseEach"), fallback);
    }

    [[nodiscard]] bool hasChooseFromList() const
    {
        return link.has(QStringLiteral("ChooseFromList"));
    }

    [[nodiscard]] QString chooseFromList(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChooseFromList"), fallback);
    }

    [[nodiscard]] bool hasChooseNoted() const
    {
        return link.has(QStringLiteral("ChooseNoted"));
    }

    [[nodiscard]] bool hasChooseNumberSubAbility() const
    {
        return link.has(QStringLiteral("ChooseNumberSubAbility"));
    }

    [[nodiscard]] bool hasChooseType2() const
    {
        return link.has(QStringLiteral("ChooseType2"));
    }

    [[nodiscard]] bool hasColorsFrom() const
    {
        return link.has(QStringLiteral("ColorsFrom"));
    }

    [[nodiscard]] bool hasControlledByPlayer() const
    {
        return link.has(QStringLiteral("ControlledByPlayer"));
    }

    [[nodiscard]] QString controlledByPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ControlledByPlayer"), fallback);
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

    [[nodiscard]] bool hasDefinedCards() const
    {
        return link.has(QStringLiteral("DefinedCards"));
    }

    [[nodiscard]] QString definedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedCards"), fallback);
    }

    [[nodiscard]] QString eachBasicType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EachBasicType"), fallback);
    }

    [[nodiscard]] QString exclude(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Exclude"), fallback);
    }

    [[nodiscard]] QString excludeChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcludeChosen"), fallback);
    }

    [[nodiscard]] bool hasExcludeColorsFrom() const
    {
        return link.has(QStringLiteral("ExcludeColorsFrom"));
    }

    [[nodiscard]] QString excludeColorsFrom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcludeColorsFrom"), fallback);
    }

    [[nodiscard]] bool hasForgetChosen() const
    {
        return link.has(QStringLiteral("ForgetChosen"));
    }

    [[nodiscard]] QString forgetChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetChosen"), fallback);
    }

    [[nodiscard]] QString forgetOtherRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherRemembered"), fallback);
    }

    [[nodiscard]] bool hasHighest() const
    {
        return link.has(QStringLiteral("Highest"));
    }

    [[nodiscard]] QString imprintChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintChosen"), fallback);
    }

    [[nodiscard]] QString invalidTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("InvalidTypes"), fallback);
    }

    [[nodiscard]] bool hasKeepSecret() const
    {
        return link.has(QStringLiteral("KeepSecret"));
    }

    [[nodiscard]] QString listTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ListTitle"), fallback);
    }

    [[nodiscard]] bool hasLowest() const
    {
        return link.has(QStringLiteral("Lowest"));
    }

    [[nodiscard]] QString mandatory(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mandatory"), fallback);
    }

    [[nodiscard]] bool hasMatchedAbility() const
    {
        return link.has(QStringLiteral("MatchedAbility"));
    }

    [[nodiscard]] bool hasMax() const
    {
        return link.has(QStringLiteral("Max"));
    }

    [[nodiscard]] QString max(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Max"), fallback);
    }

    [[nodiscard]] bool hasMin() const
    {
        return link.has(QStringLiteral("Min"));
    }

    [[nodiscard]] QString min(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Min"), fallback);
    }

    [[nodiscard]] bool hasMinAmount() const
    {
        return link.has(QStringLiteral("MinAmount"));
    }

    [[nodiscard]] QString minAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MinAmount"), fallback);
    }

    [[nodiscard]] bool hasMostPrevalentInDefinedZone() const
    {
        return link.has(QStringLiteral("MostPrevalentInDefinedZone"));
    }

    [[nodiscard]] QString name(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Name"), fallback);
    }

    [[nodiscard]] bool hasNotLowest() const
    {
        return link.has(QStringLiteral("NotLowest"));
    }

    [[nodiscard]] bool hasRandom() const
    {
        return link.has(QStringLiteral("Random"));
    }

    [[nodiscard]] QString random(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Random"), fallback);
    }

    [[nodiscard]] bool hasRememberChosen() const
    {
        return link.has(QStringLiteral("RememberChosen"));
    }

    [[nodiscard]] QString rememberChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChosen"), fallback);
    }

    [[nodiscard]] bool hasRememberHighest() const
    {
        return link.has(QStringLiteral("RememberHighest"));
    }

    [[nodiscard]] QString rememberHighest(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberHighest"), fallback);
    }

    [[nodiscard]] QString reveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Reveal"), fallback);
    }

    [[nodiscard]] bool hasSacValid() const
    {
        return link.has(QStringLiteral("SacValid"));
    }

    [[nodiscard]] bool hasSecretly() const
    {
        return link.has(QStringLiteral("Secretly"));
    }

    [[nodiscard]] QString secretly(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Secretly"), fallback);
    }

    [[nodiscard]] QString selectPrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SelectPrompt"), fallback);
    }

    [[nodiscard]] QString setChosenMode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SetChosenMode"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] bool hasStartingWith() const
    {
        return link.has(QStringLiteral("StartingWith"));
    }

    [[nodiscard]] QString startingWith(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StartingWith"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasTargetMax() const
    {
        return link.has(QStringLiteral("TargetMax"));
    }

    [[nodiscard]] bool hasTargetMin() const
    {
        return link.has(QStringLiteral("TargetMin"));
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasTgtZone() const
    {
        return link.has(QStringLiteral("TgtZone"));
    }

    [[nodiscard]] bool hasTwoColors() const
    {
        return link.has(QStringLiteral("TwoColors"));
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }

    [[nodiscard]] bool hasTypesFromDefined() const
    {
        return link.has(QStringLiteral("TypesFromDefined"));
    }

    [[nodiscard]] bool hasUnmatchedAbility() const
    {
        return link.has(QStringLiteral("UnmatchedAbility"));
    }

    [[nodiscard]] bool hasUpTo() const
    {
        return link.has(QStringLiteral("UpTo"));
    }

    [[nodiscard]] bool hasValidCards() const
    {
        return link.has(QStringLiteral("ValidCards"));
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] QString validDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidDescription"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] bool hasValidTypes() const
    {
        return link.has(QStringLiteral("ValidTypes"));
    }

    [[nodiscard]] QString validTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTypes"), fallback);
    }

    [[nodiscard]] bool hasWithTotalPower() const
    {
        return link.has(QStringLiteral("WithTotalPower"));
    }

    [[nodiscard]] QString withTotalPower(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithTotalPower"), fallback);
    }

    [[nodiscard]] QString zone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Zone"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CHOOSE_LINK_SPEC_H
