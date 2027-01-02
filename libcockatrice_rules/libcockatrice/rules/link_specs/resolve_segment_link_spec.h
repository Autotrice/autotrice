// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RESOLVE_SEGMENT_LINK_SPEC_H
#define COCKATRICE_RULES_RESOLVE_SEGMENT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the resolve segment code reads from a link. Each has its absent-param default: an empty string, or false.
class ResolveSegmentLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] bool hasClearNotedCardsFor() const
    {
        return link.has(QStringLiteral("ClearNotedCardsFor"));
    }

    [[nodiscard]] QString clearNotedCardsFor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearNotedCardsFor"), fallback);
    }

    [[nodiscard]] bool hasConditionCheckSVar() const
    {
        return link.has(QStringLiteral("ConditionCheckSVar"));
    }

    [[nodiscard]] QString conditionCheckSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionCheckSVar"), fallback);
    }

    [[nodiscard]] bool hasConniveStage() const
    {
        return link.has(QStringLiteral("ConniveStage"));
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

    [[nodiscard]] QString forgetObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetObjects"), fallback);
    }

    [[nodiscard]] bool hasImprintCards() const
    {
        return link.has(QStringLiteral("ImprintCards"));
    }

    [[nodiscard]] QString imprintCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintCards"), fallback);
    }

    [[nodiscard]] bool hasCardsNotedFor() const
    {
        return link.has(QStringLiteral("NoteCardsFor"));
    }

    [[nodiscard]] QString cardsNotedFor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoteCardsFor"), fallback);
    }

    [[nodiscard]] QString numCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumCards"), fallback);
    }

    [[nodiscard]] bool hasOptionalLateDescription() const
    {
        return link.has(QStringLiteral("OptionalLateDescription"));
    }

    [[nodiscard]] bool hasOrOtherConditionSVarCompare() const
    {
        return link.has(QStringLiteral("OrOtherConditionSVarCompare"));
    }

    [[nodiscard]] QString rememberAll(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAll"), fallback);
    }

    [[nodiscard]] QString rememberDiscarded(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscarded"), fallback);
    }

    [[nodiscard]] QString rememberManifested(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberManifested"), fallback);
    }

    [[nodiscard]] bool hasRememberObjects() const
    {
        return link.has(QStringLiteral("RememberObjects"));
    }

    [[nodiscard]] QString rememberObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberObjects"), fallback);
    }

    [[nodiscard]] QString rememberZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberZone"), fallback);
    }

    [[nodiscard]] QString sacValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SacValid"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] bool hasTurnUpStage() const
    {
        return link.has(QStringLiteral("TurnUpStage"));
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] bool hasValidCard() const
    {
        return link.has(QStringLiteral("ValidCard"));
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }

    [[nodiscard]] bool choosesFromGraveyard() const
    {
        return link.api == QLatin1String("ChooseCard") &&
               link.param(QStringLiteral("ChoiceZone")).trimmed() == QLatin1String("Graveyard");
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString __DropNotedFor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("__DropNotedFor"), fallback);
    }

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString clearImprinted(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearImprinted"), fallback);
    }

    [[nodiscard]] QString clearNamedCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearNamedCard"), fallback);
    }

    [[nodiscard]] QString clearRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearRemembered"), fallback);
    }

    [[nodiscard]] bool hasConditionDefined() const
    {
        return link.has(QStringLiteral("ConditionDefined"));
    }

    [[nodiscard]] QString conditionDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionDefined"), fallback);
    }

    [[nodiscard]] QString emptyRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EmptyRemembered"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString rememberTokens(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTokens"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasTempRemember() const
    {
        return link.has(QStringLiteral("TempRemember"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RESOLVE_SEGMENT_LINK_SPEC_H
