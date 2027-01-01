// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_EXPAND_LINK_SPEC_H
#define COCKATRICE_RULES_LINK_EXPAND_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys link expansion reads from a link. Each has its absent-param default: an empty string, or false.
class ExpandLinkSpec : public LinkSpec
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

    [[nodiscard]] QString atRandom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtRandom"), fallback);
    }

    [[nodiscard]] QString branchConditionSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("BranchConditionSVar"), fallback);
    }

    [[nodiscard]] QString branchConditionSVarCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("BranchConditionSVarCompare"), fallback);
    }

    [[nodiscard]] QString canRepeatModes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CanRepeatModes"), fallback);
    }

    [[nodiscard]] bool hasCantChooseSubAbility() const
    {
        return link.has(QStringLiteral("CantChooseSubAbility"));
    }

    [[nodiscard]] QString cantChooseSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CantChooseSubAbility"), fallback);
    }

    [[nodiscard]] QString changeNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeNum"), fallback);
    }

    [[nodiscard]] QString changeTypeDesc(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeTypeDesc"), fallback);
    }

    [[nodiscard]] QString charmNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CharmNum"), fallback);
    }

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] bool hasChooseSubAbility() const
    {
        return link.has(QStringLiteral("ChooseSubAbility"));
    }

    [[nodiscard]] QString chooseSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChooseSubAbility"), fallback);
    }

    [[nodiscard]] QString chooser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Chooser"), fallback);
    }

    [[nodiscard]] QString cloneTarget(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CloneTarget"), fallback);
    }

    [[nodiscard]] bool hasConditionCheckSVar() const
    {
        return link.has(QStringLiteral("ConditionCheckSVar"));
    }

    [[nodiscard]] QString conditionDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionDefined"), fallback);
    }

    [[nodiscard]] bool hasConditionPresent() const
    {
        return link.has(QStringLiteral("ConditionPresent"));
    }

    [[nodiscard]] bool hasController() const
    {
        return link.has(QStringLiteral("Controller"));
    }

    [[nodiscard]] QString controller(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Controller"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] bool hasCumulativeUpkeep() const
    {
        return link.has(QStringLiteral("CumulativeUpkeep"));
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

    [[nodiscard]] bool hasEachVote() const
    {
        return link.has(QStringLiteral("EachVote"));
    }

    [[nodiscard]] QString fallbackAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FallbackAbility"), fallback);
    }

    [[nodiscard]] bool hasForgetPlayed() const
    {
        return link.has(QStringLiteral("ForgetPlayed"));
    }

    [[nodiscard]] QString haunting(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Haunting"), fallback);
    }

    [[nodiscard]] bool hasMaxRepeat() const
    {
        return link.has(QStringLiteral("MaxRepeat"));
    }

    [[nodiscard]] QString minCharmNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MinCharmNum"), fallback);
    }

    [[nodiscard]] QString numRandomChoices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumRandomChoices"), fallback);
    }

    [[nodiscard]] QString optionPrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OptionPrompt"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] bool hasOrOtherConditionSVarCompare() const
    {
        return link.has(QStringLiteral("OrOtherConditionSVarCompare"));
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString pawprint(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Pawprint"), fallback);
    }

    [[nodiscard]] QString random(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Random"), fallback);
    }

    [[nodiscard]] QString randomCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomCompare"), fallback);
    }

    [[nodiscard]] QString randomCompareSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomCompareSVar"), fallback);
    }

    [[nodiscard]] QString rememberAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAmount"), fallback);
    }

    [[nodiscard]] QString rememberCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCards"), fallback);
    }

    [[nodiscard]] QString rememberChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChanged"), fallback);
    }

    [[nodiscard]] QString rememberChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChosen"), fallback);
    }

    [[nodiscard]] QString rememberControlled(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberControlled"), fallback);
    }

    [[nodiscard]] QString rememberDamaged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDamaged"), fallback);
    }

    [[nodiscard]] QString rememberDiscarded(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscarded"), fallback);
    }

    [[nodiscard]] QString rememberExchanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberExchanged"), fallback);
    }

    [[nodiscard]] bool hasRememberPlayed() const
    {
        return link.has(QStringLiteral("RememberPlayed"));
    }

    [[nodiscard]] QString rememberPut(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberPut"), fallback);
    }

    [[nodiscard]] QString rememberRemoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRemoved"), fallback);
    }

    [[nodiscard]] QString rememberVotedObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberVotedObjects"), fallback);
    }

    [[nodiscard]] QString repeatOptionalMessage(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatOptionalMessage"), fallback);
    }

    [[nodiscard]] QString repeatSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatSubAbility"), fallback);
    }

    [[nodiscard]] bool hasRevealFirst() const
    {
        return link.has(QStringLiteral("RevealFirst"));
    }

    [[nodiscard]] bool hasSacValid() const
    {
        return link.has(QStringLiteral("SacValid"));
    }

    [[nodiscard]] QString setChosenMode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SetChosenMode"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] bool hasSubAbility() const
    {
        return link.has(QStringLiteral("SubAbility"));
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasTempRemember() const
    {
        return link.has(QStringLiteral("TempRemember"));
    }

    [[nodiscard]] QString tokenRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TokenRemembered"), fallback);
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] QString unlessCost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UnlessCost"), fallback);
    }

    [[nodiscard]] bool hasUnlessTriggerCost() const
    {
        return link.has(QStringLiteral("UnlessTriggerCost"));
    }

    [[nodiscard]] bool hasValidNewFace() const
    {
        return link.has(QStringLiteral("ValidNewFace"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] bool hasVoteCard() const
    {
        return link.has(QStringLiteral("VoteCard"));
    }

    [[nodiscard]] QString voteCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteCard"), fallback);
    }

    [[nodiscard]] bool hasVotePlayer() const
    {
        return link.has(QStringLiteral("VotePlayer"));
    }

    [[nodiscard]] QString zone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Zone"), fallback);
    }

    [[nodiscard]] bool hasConditionDefined() const
    {
        return link.has(QStringLiteral("ConditionDefined"));
    }

    [[nodiscard]] QString conditionPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent"), fallback);
    }

    [[nodiscard]] QString conditionSVarCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionSVarCompare"), fallback);
    }

    [[nodiscard]] bool hasExcessSVar() const
    {
        return link.has(QStringLiteral("ExcessSVar"));
    }

    [[nodiscard]] QString excessSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVar"), fallback);
    }

    [[nodiscard]] QString lifeAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LifeAmount"), fallback);
    }

    [[nodiscard]] bool hasModeCost() const
    {
        return link.has(QStringLiteral("ModeCost"));
    }

    [[nodiscard]] QString modeCost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ModeCost"), fallback);
    }

    [[nodiscard]] QString noReveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoReveal"), fallback);
    }

    [[nodiscard]] bool hasNoteCardsFor() const
    {
        return link.has(QStringLiteral("NoteCardsFor"));
    }

    [[nodiscard]] QString cardsNotedFor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoteCardsFor"), fallback);
    }

    [[nodiscard]] bool hasOptional() const
    {
        return link.has(QStringLiteral("Optional"));
    }

    [[nodiscard]] QString precostDesc(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PrecostDesc"), fallback);
    }

    [[nodiscard]] QString rememberCopies(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberCopies"), fallback);
    }

    [[nodiscard]] QString rememberTokens(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTokens"), fallback);
    }

    [[nodiscard]] QString resultSubAbilities(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ResultSubAbilities"), fallback);
    }

    [[nodiscard]] QString subtract(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Subtract"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LINK_EXPAND_LINK_SPEC_H
