// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CHOOSE_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CHOOSE_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the choice-effect link keys read by `choose.cpp` and `choose_handler.cpp`.
struct ChooseLineSpec
{
    bool hasAmount = false;
    QString amount;
    bool hasAtRandom = false;
    QString atRandom;
    bool hasChangeType = false;
    QString changeType;
    bool hasChoiceController = false;
    QString choiceController;
    bool hasChoiceGreatest = false;
    QString choiceGreatest;
    QString choiceOwner;
    QString choicePrompt;
    QString choiceTitle;
    bool hasChoiceZone = false;
    QString choiceZone;
    bool hasChoices = false;
    QString choicesRaw;
    QString choices;
    bool hasChooseAnyNumber = false;
    bool chooseAnyNumber = false;
    bool hasChooseEach = false;
    QString chooseEachRaw;
    bool hasChooseFromList = false;
    QString chooseFromListRaw;
    QString chooseFromList;
    bool hasChooseNoted = false;
    bool hasChooseNumberSubAbility = false;
    bool hasChooseType2 = false;
    bool hasColorsFrom = false;
    bool hasControlledByPlayer = false;
    QString controlledByPlayer;
    QString counterTypeRaw;
    bool hasDefined = false;
    QString defined;
    bool hasDefinedCards = false;
    QString definedCards;
    bool eachBasicType = false;
    QString excludeRaw;
    bool excludeChosen = false;
    bool hasExcludeColorsFrom = false;
    QString excludeColorsFrom;
    bool hasForgetChosen = false;
    QString forgetChosen;
    bool forgetOtherRemembered = false;
    bool hasHighest = false;
    bool imprintChosen = false;
    QString invalidTypesRaw;
    bool hasKeepSecret = false;
    QString listTitle;
    bool hasLowest = false;
    bool mandatory = false;
    bool hasMatchedAbility = false;
    bool hasMax = false;
    QString max;
    bool hasMin = false;
    QString min;
    bool hasMinAmount = false;
    QString minAmount;
    bool hasMostPrevalentInDefinedZone = false;
    QString name;
    bool hasNotLowest = false;
    bool hasRandom = false;
    QString random;
    bool hasRememberChosen = false;
    bool rememberChosen = false;
    bool hasRememberHighest = false;
    bool rememberHighest = false;
    bool reveal = false;
    bool hasSacValid = false;
    bool hasSecretly = false;
    QString secretly;
    QString selectPrompt;
    bool setChosenMode = false;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;
    QString spellDescription;
    bool hasStartingWith = false;
    QString startingWith;
    QString subAbility;
    bool hasTargetMax = false;
    bool hasTargetMin = false;
    QString targetMin;
    bool hasTgtZone = false;
    bool hasTwoColors = false;
    QString type;
    bool hasTypesFromDefined = false;
    bool hasUnmatchedAbility = false;
    bool hasUpTo = false;
    bool hasValidCards = false;
    QString validCardsRaw;
    QString validCards;
    QString validDescription;
    bool hasValidTgts = false;
    QString validTgtsRaw;
    bool hasValidTypes = false;
    QString validTypesRaw;
    bool hasWithTotalPower = false;
    QString withTotalPower;
    QString zone;

    [[nodiscard]] QString choiceZoneOr(const QString &fallback) const
    {
        return hasChoiceZone ? choiceZone : fallback;
    }

    [[nodiscard]] QString choicesOr(const QString &fallback) const
    {
        return hasChoices ? choices : fallback;
    }

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? defined : fallback;
    }

    [[nodiscard]] QString spellDescriptionOr(const QString &fallback) const
    {
        return hasSpellDescription ? spellDescriptionRaw : fallback;
    }

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static ChooseLineSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ChooseLineSpec spec;
        spec.hasAmount = ability.has(QStringLiteral("Amount"));
        spec.amount = ability.param(QStringLiteral("Amount")).trimmed();
        spec.hasAtRandom = ability.has(QStringLiteral("AtRandom"));
        spec.atRandom = ability.param(QStringLiteral("AtRandom")).trimmed();
        spec.hasChangeType = ability.has(QStringLiteral("ChangeType"));
        spec.changeType = ability.param(QStringLiteral("ChangeType")).trimmed();
        spec.hasChoiceController = ability.has(QStringLiteral("ChoiceController"));
        spec.choiceController = ability.param(QStringLiteral("ChoiceController")).trimmed();
        spec.hasChoiceGreatest = ability.has(QStringLiteral("ChoiceGreatest"));
        spec.choiceGreatest = ability.param(QStringLiteral("ChoiceGreatest")).trimmed();
        spec.choiceOwner = ability.param(QStringLiteral("ChoiceOwner")).trimmed();
        spec.choicePrompt = ability.param(QStringLiteral("ChoicePrompt")).trimmed();
        spec.choiceTitle = ability.param(QStringLiteral("ChoiceTitle")).trimmed();
        spec.hasChoiceZone = ability.has(QStringLiteral("ChoiceZone"));
        spec.choiceZone = ability.param(QStringLiteral("ChoiceZone")).trimmed();
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.choices = spec.choicesRaw.trimmed();
        spec.hasChooseAnyNumber = ability.has(QStringLiteral("ChooseAnyNumber"));
        spec.chooseAnyNumber = saysTrue(ability.param(QStringLiteral("ChooseAnyNumber")));
        spec.hasChooseEach = ability.has(QStringLiteral("ChooseEach"));
        spec.chooseEachRaw = ability.param(QStringLiteral("ChooseEach"));
        spec.hasChooseFromList = ability.has(QStringLiteral("ChooseFromList"));
        spec.chooseFromListRaw = ability.param(QStringLiteral("ChooseFromList"));
        spec.chooseFromList = spec.chooseFromListRaw.trimmed();
        spec.hasChooseNoted = ability.has(QStringLiteral("ChooseNoted"));
        spec.hasChooseNumberSubAbility = ability.has(QStringLiteral("ChooseNumberSubAbility"));
        spec.hasChooseType2 = ability.has(QStringLiteral("ChooseType2"));
        spec.hasColorsFrom = ability.has(QStringLiteral("ColorsFrom"));
        spec.hasControlledByPlayer = ability.has(QStringLiteral("ControlledByPlayer"));
        spec.controlledByPlayer = ability.param(QStringLiteral("ControlledByPlayer")).trimmed();
        spec.counterTypeRaw = ability.param(QStringLiteral("CounterType"));
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedCards = ability.has(QStringLiteral("DefinedCards"));
        spec.definedCards = ability.param(QStringLiteral("DefinedCards")).trimmed();
        spec.eachBasicType = saysTrue(ability.param(QStringLiteral("EachBasicType")));
        spec.excludeRaw = ability.param(QStringLiteral("Exclude"));
        spec.excludeChosen = saysTrue(ability.param(QStringLiteral("ExcludeChosen")));
        spec.hasExcludeColorsFrom = ability.has(QStringLiteral("ExcludeColorsFrom"));
        spec.excludeColorsFrom = ability.param(QStringLiteral("ExcludeColorsFrom")).trimmed();
        spec.hasForgetChosen = ability.has(QStringLiteral("ForgetChosen"));
        spec.forgetChosen = ability.param(QStringLiteral("ForgetChosen")).trimmed();
        spec.forgetOtherRemembered = saysTrue(ability.param(QStringLiteral("ForgetOtherRemembered")));
        spec.hasHighest = ability.has(QStringLiteral("Highest"));
        spec.imprintChosen = saysTrue(ability.param(QStringLiteral("ImprintChosen")));
        spec.invalidTypesRaw = ability.param(QStringLiteral("InvalidTypes"));
        spec.hasKeepSecret = ability.has(QStringLiteral("KeepSecret"));
        spec.listTitle = ability.param(QStringLiteral("ListTitle")).trimmed();
        spec.hasLowest = ability.has(QStringLiteral("Lowest"));
        spec.mandatory = saysTrue(ability.param(QStringLiteral("Mandatory")));
        spec.hasMatchedAbility = ability.has(QStringLiteral("MatchedAbility"));
        spec.hasMax = ability.has(QStringLiteral("Max"));
        spec.max = ability.param(QStringLiteral("Max")).trimmed();
        spec.hasMin = ability.has(QStringLiteral("Min"));
        spec.min = ability.param(QStringLiteral("Min")).trimmed();
        spec.hasMinAmount = ability.has(QStringLiteral("MinAmount"));
        spec.minAmount = ability.param(QStringLiteral("MinAmount")).trimmed();
        spec.hasMostPrevalentInDefinedZone = ability.has(QStringLiteral("MostPrevalentInDefinedZone"));
        spec.name = ability.param(QStringLiteral("Name")).trimmed();
        spec.hasNotLowest = ability.has(QStringLiteral("NotLowest"));
        spec.hasRandom = ability.has(QStringLiteral("Random"));
        spec.random = ability.param(QStringLiteral("Random")).trimmed();
        spec.hasRememberChosen = ability.has(QStringLiteral("RememberChosen"));
        spec.rememberChosen = saysTrue(ability.param(QStringLiteral("RememberChosen")));
        spec.hasRememberHighest = ability.has(QStringLiteral("RememberHighest"));
        spec.rememberHighest = saysTrue(ability.param(QStringLiteral("RememberHighest")));
        spec.reveal = saysTrue(ability.param(QStringLiteral("Reveal")));
        spec.hasSacValid = ability.has(QStringLiteral("SacValid"));
        spec.hasSecretly = ability.has(QStringLiteral("Secretly"));
        spec.secretly = ability.param(QStringLiteral("Secretly")).trimmed();
        spec.selectPrompt = ability.param(QStringLiteral("SelectPrompt")).trimmed();
        spec.setChosenMode = saysTrue(ability.param(QStringLiteral("SetChosenMode")));
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        spec.spellDescription = spec.spellDescriptionRaw.trimmed();
        spec.hasStartingWith = ability.has(QStringLiteral("StartingWith"));
        spec.startingWith = ability.param(QStringLiteral("StartingWith")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasTargetMax = ability.has(QStringLiteral("TargetMax"));
        spec.hasTargetMin = ability.has(QStringLiteral("TargetMin"));
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
        spec.hasTwoColors = ability.has(QStringLiteral("TwoColors"));
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        spec.hasTypesFromDefined = ability.has(QStringLiteral("TypesFromDefined"));
        spec.hasUnmatchedAbility = ability.has(QStringLiteral("UnmatchedAbility"));
        spec.hasUpTo = ability.has(QStringLiteral("UpTo"));
        spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        spec.validCards = spec.validCardsRaw.trimmed();
        spec.validDescription = ability.param(QStringLiteral("ValidDescription")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        spec.hasValidTypes = ability.has(QStringLiteral("ValidTypes"));
        spec.validTypesRaw = ability.param(QStringLiteral("ValidTypes"));
        spec.hasWithTotalPower = ability.has(QStringLiteral("WithTotalPower"));
        spec.withTotalPower = ability.param(QStringLiteral("WithTotalPower")).trimmed();
        spec.zone = ability.param(QStringLiteral("Zone")).trimmed();
        return spec;
    }

    static std::shared_ptr<const ChooseLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ChooseLineSpec>(ability, &ChooseLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CHOOSE_LINE_SPEC_H
