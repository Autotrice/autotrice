// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LINK_EXPAND_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LINK_EXPAND_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the link-expansion keys read by `link_expand.cpp`.
struct LinkExpandSpec
{
    bool hasAmount = false;
    QString amount;
    bool atRandom = false;
    QString branchConditionSVar;
    bool hasBranchConditionSVarCompare = false;
    QString branchConditionSVarCompareRaw;
    bool canRepeatModes = false;
    bool hasCantChooseSubAbility = false;
    QString cantChooseSubAbility;
    QString changeNumRaw;
    bool hasChangeTypeDesc = false;
    QString changeTypeDesc;
    QString charmNum;
    bool hasChoicePrompt = false;
    QString choicePromptRaw;
    bool hasChoiceTitle = false;
    QString choiceTitleRaw;
    QString choicesRaw;
    QStringList choicesComma;
    bool hasChooseSubAbility = false;
    QString chooseSubAbility;
    QString chooser;
    QString cloneTarget;
    bool hasConditionCheckSVar = false;
    bool hasConditionDefined = false;
    QString conditionDefined;
    bool hasConditionPresent = false;
    QString conditionPresent;
    QString conditionSVarCompare;
    bool hasController = false;
    QString controller;
    QString counterType;
    bool hasCumulativeUpkeep = false;
    QString definedRaw;
    QString defined;
    bool hasDefinedPlayer = false;
    QString definedPlayer;
    bool hasEachVote = false;
    bool hasExcessSVar = false;
    QString excessSVar;
    QString fallbackAbility;
    bool hasForgetPlayed = false;
    bool haunting = false;
    QString lifeAmountRaw;
    bool hasMaxRepeat = false;
    QString minCharmNum;
    bool hasModeCost = false;
    QString modeCost;
    bool noReveal = false;
    bool hasNoteCardsFor = false;
    QString cardsNotedFor;
    QString numRandomChoices;
    QString optionPrompt;
    bool hasOptional = false;
    bool optional = false;
    bool hasOrOtherConditionSVarCompare = false;
    QString origin;
    int pawprint = 0;
    QString precostDesc;
    QString random;
    QString randomCompareRaw;
    QString randomCompareSVarRaw;
    bool rememberAmount = false;
    bool rememberCards = false;
    bool rememberChanged = false;
    bool rememberChosen = false;
    bool rememberControlled = false;
    bool rememberCopies = false;
    bool rememberDamaged = false;
    bool rememberDiscarded = false;
    bool rememberExchanged = false;
    bool hasRememberPlayed = false;
    bool rememberPut = false;
    bool rememberRemoved = false;
    bool rememberTokens = false;
    bool rememberVotedObjects = false;
    QString repeatOptionalMessage;
    QString repeatSubAbility;
    QString resultSubAbilitiesRaw;
    bool hasRevealFirst = false;
    bool hasSacValid = false;
    bool setChosenMode = false;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;
    QString spellDescription;
    bool hasSubAbility = false;
    QString subAbilityRaw;
    QString subAbility;
    bool subtract = false;
    QString targetMin;
    bool hasTempRemember = false;
    QString tokenRemembered;
    bool hasUnlessCost = false;
    QString unlessCost;
    bool hasUnlessTriggerCost = false;
    bool hasValidNewFace = false;
    bool hasValidTgts = false;
    QString validTgts;
    bool hasVoteCard = false;
    QString voteCardRaw;
    bool hasVotePlayer = false;
    QString zone;

    [[nodiscard]] QString branchConditionSVarCompareOr(const QString &fallback) const
    {
        return hasBranchConditionSVarCompare ? branchConditionSVarCompareRaw.trimmed() : fallback;
    }

    [[nodiscard]] QString changeTypeDescOr(const QString &fallback) const
    {
        return hasChangeTypeDesc ? changeTypeDesc : fallback;
    }

    [[nodiscard]] QString choicePromptOr(const QString &fallback) const
    {
        return hasChoicePrompt ? choicePromptRaw : fallback;
    }

    [[nodiscard]] QString choiceTitleOr(const QString &fallback) const
    {
        return hasChoiceTitle ? choiceTitleRaw : fallback;
    }

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return definedRaw.isEmpty() ? fallback : defined;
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

    static LinkExpandSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        LinkExpandSpec spec;
        spec.hasAmount = ability.has(QStringLiteral("Amount"));
        spec.amount = ability.param(QStringLiteral("Amount")).trimmed();
        spec.atRandom = saysTrue(ability.param(QStringLiteral("AtRandom")));
        spec.branchConditionSVar = ability.param(QStringLiteral("BranchConditionSVar")).trimmed();
        spec.hasBranchConditionSVarCompare = ability.has(QStringLiteral("BranchConditionSVarCompare"));
        spec.branchConditionSVarCompareRaw = ability.param(QStringLiteral("BranchConditionSVarCompare"));
        spec.canRepeatModes = ability.param(QStringLiteral("CanRepeatModes"))
                                  .trimmed()
                                  .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.hasCantChooseSubAbility = ability.has(QStringLiteral("CantChooseSubAbility"));
        spec.cantChooseSubAbility = ability.param(QStringLiteral("CantChooseSubAbility")).trimmed();
        spec.changeNumRaw = ability.param(QStringLiteral("ChangeNum"));
        spec.hasChangeTypeDesc = ability.has(QStringLiteral("ChangeTypeDesc"));
        spec.changeTypeDesc = ability.param(QStringLiteral("ChangeTypeDesc")).trimmed();
        spec.charmNum = ability.param(QStringLiteral("CharmNum")).trimmed();
        spec.hasChoicePrompt = ability.has(QStringLiteral("ChoicePrompt"));
        spec.choicePromptRaw = ability.param(QStringLiteral("ChoicePrompt"));
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        spec.choiceTitleRaw = ability.param(QStringLiteral("ChoiceTitle"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.choicesComma = spec.choicesRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
        spec.hasChooseSubAbility = ability.has(QStringLiteral("ChooseSubAbility"));
        spec.chooseSubAbility = ability.param(QStringLiteral("ChooseSubAbility")).trimmed();
        spec.chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        spec.cloneTarget = ability.param(QStringLiteral("CloneTarget")).trimmed();
        spec.hasConditionCheckSVar = ability.has(QStringLiteral("ConditionCheckSVar"));
        spec.hasConditionDefined = ability.has(QStringLiteral("ConditionDefined"));
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.hasConditionPresent = ability.has(QStringLiteral("ConditionPresent"));
        spec.conditionPresent = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        spec.conditionSVarCompare = ability.param(QStringLiteral("ConditionSVarCompare")).trimmed();
        spec.hasController = ability.has(QStringLiteral("Controller"));
        spec.controller = ability.param(QStringLiteral("Controller")).trimmed();
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasCumulativeUpkeep = ability.has(QStringLiteral("CumulativeUpkeep"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        spec.hasEachVote = ability.has(QStringLiteral("EachVote"));
        spec.hasExcessSVar = ability.has(QStringLiteral("ExcessSVar"));
        spec.excessSVar = ability.param(QStringLiteral("ExcessSVar")).trimmed();
        spec.fallbackAbility = ability.param(QStringLiteral("FallbackAbility")).trimmed();
        spec.hasForgetPlayed = ability.has(QStringLiteral("ForgetPlayed"));
        spec.haunting = saysTrue(ability.param(QStringLiteral("Haunting")));
        spec.lifeAmountRaw = ability.param(QStringLiteral("LifeAmount"));
        spec.hasMaxRepeat = ability.has(QStringLiteral("MaxRepeat"));
        spec.minCharmNum = ability.param(QStringLiteral("MinCharmNum")).trimmed();
        spec.hasModeCost = ability.has(QStringLiteral("ModeCost"));
        spec.modeCost = ability.param(QStringLiteral("ModeCost")).trimmed();
        spec.noReveal = saysTrue(ability.param(QStringLiteral("NoReveal")));
        spec.hasNoteCardsFor = ability.has(QStringLiteral("NoteCardsFor"));
        spec.cardsNotedFor = ability.param(QStringLiteral("NoteCardsFor")).trimmed();
        spec.numRandomChoices = ability.param(QStringLiteral("NumRandomChoices")).trimmed();
        spec.optionPrompt = ability.param(QStringLiteral("OptionPrompt")).trimmed();
        spec.hasOptional = ability.has(QStringLiteral("Optional"));
        spec.optional = saysTrue(ability.param(QStringLiteral("Optional")));
        spec.hasOrOtherConditionSVarCompare = ability.has(QStringLiteral("OrOtherConditionSVarCompare"));
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.pawprint = ability.param(QStringLiteral("Pawprint")).trimmed().toInt();
        spec.precostDesc = ability.param(QStringLiteral("PrecostDesc")).trimmed();
        spec.random = ability.param(QStringLiteral("Random")).trimmed();
        spec.randomCompareRaw = ability.param(QStringLiteral("RandomCompare"));
        spec.randomCompareSVarRaw = ability.param(QStringLiteral("RandomCompareSVar"));
        spec.rememberAmount = saysTrue(ability.param(QStringLiteral("RememberAmount")));
        spec.rememberCards = saysTrue(ability.param(QStringLiteral("RememberCards")));
        spec.rememberChanged = saysTrue(ability.param(QStringLiteral("RememberChanged")));
        spec.rememberChosen = saysTrue(ability.param(QStringLiteral("RememberChosen")));
        spec.rememberControlled = saysTrue(ability.param(QStringLiteral("RememberControlled")));
        spec.rememberCopies = saysTrue(ability.param(QStringLiteral("RememberCopies")));
        spec.rememberDamaged = saysTrue(ability.param(QStringLiteral("RememberDamaged")));
        spec.rememberDiscarded = saysTrue(ability.param(QStringLiteral("RememberDiscarded")));
        spec.rememberExchanged = saysTrue(ability.param(QStringLiteral("RememberExchanged")));
        spec.hasRememberPlayed = ability.has(QStringLiteral("RememberPlayed"));
        spec.rememberPut = saysTrue(ability.param(QStringLiteral("RememberPut")));
        spec.rememberRemoved = saysTrue(ability.param(QStringLiteral("RememberRemoved")));
        spec.rememberTokens = saysTrue(ability.param(QStringLiteral("RememberTokens")));
        spec.rememberVotedObjects = saysTrue(ability.param(QStringLiteral("RememberVotedObjects")));
        spec.repeatOptionalMessage = ability.param(QStringLiteral("RepeatOptionalMessage")).trimmed();
        spec.repeatSubAbility = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
        spec.resultSubAbilitiesRaw = ability.param(QStringLiteral("ResultSubAbilities"));
        spec.hasRevealFirst = ability.has(QStringLiteral("RevealFirst"));
        spec.hasSacValid = ability.has(QStringLiteral("SacValid"));
        spec.setChosenMode =
            ability.param(QStringLiteral("SetChosenMode")).compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        spec.spellDescription = spec.spellDescriptionRaw.trimmed();
        spec.hasSubAbility = ability.has(QStringLiteral("SubAbility"));
        spec.subAbilityRaw = ability.param(QStringLiteral("SubAbility"));
        spec.subAbility = spec.subAbilityRaw.trimmed();
        spec.subtract = saysTrue(ability.param(QStringLiteral("Subtract")));
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.hasTempRemember = ability.has(QStringLiteral("TempRemember"));
        spec.tokenRemembered = ability.param(QStringLiteral("TokenRemembered")).trimmed();
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.unlessCost = ability.param(QStringLiteral("UnlessCost")).trimmed();
        spec.hasUnlessTriggerCost = ability.has(QStringLiteral("UnlessTriggerCost"));
        spec.hasValidNewFace = ability.has(QStringLiteral("ValidNewFace"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgts = ability.param(QStringLiteral("ValidTgts")).trimmed();
        spec.hasVoteCard = ability.has(QStringLiteral("VoteCard"));
        spec.voteCardRaw = ability.param(QStringLiteral("VoteCard"));
        spec.hasVotePlayer = ability.has(QStringLiteral("VotePlayer"));
        spec.zone = ability.param(QStringLiteral("Zone")).trimmed();
        return spec;
    }

    static std::shared_ptr<const LinkExpandSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LinkExpandSpec>(ability, &LinkExpandSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LINK_EXPAND_SPEC_H
