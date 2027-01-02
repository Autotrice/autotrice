// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the segment-resolver link keys read by `resolve_segment.cpp`, `counter_spell_handler.cpp`, and
/// `pump_arm.cpp`.
struct ResolveSegmentSpec
{
    bool hasAmount = false;
    bool hasClearNotedCardsFor = false;
    QString clearNotedCardsForRaw;
    bool hasConditionCheckSVar = false;
    QString conditionCheckSVar;
    bool hasConniveStage = false;
    QString counterType;
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    QString forgetObjects;
    bool hasImprintCards = false;
    QString imprintCards;
    bool hasCardsNotedFor = false;
    QString cardsNotedFor;
    bool hasNumCards = false;
    int numCards = 1;
    bool hasOptionalLateDescription = false;
    bool hasOrOtherConditionSVarCompare = false;
    QString rememberAll;
    bool rememberDiscarded = false;
    bool rememberManifested = false;
    bool hasRememberObjects = false;
    QString rememberObjectsRaw;
    QString rememberObjects;
    QString rememberZone;
    QString sacValidRaw;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;
    QString spellDescription;
    bool hasTurnUpStage = false;
    bool hasUnlessCost = false;
    bool hasValidCard = false;
    QString validPlayerRaw;
    bool choosesFromGraveyard = false;
    bool hasValidTgts = false;
    QString dropNotedForRaw;
    bool hasChoicePrompt = false;
    QString choicePromptRaw;
    QStringList choicesComma;
    bool clearImprinted = false;
    bool clearNamedCard = false;
    bool clearRemembered = false;
    bool hasConditionDefined = false;
    QString conditionDefined;
    bool emptyRememberedRaw = false;
    QString originRaw;
    bool rememberTokens = false;
    QString subAbility;
    bool hasTempRemember = false;

    [[nodiscard]] QString choicePromptOr(const QString &fallback) const
    {
        return hasChoicePrompt ? choicePromptRaw : fallback;
    }

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? defined : fallback;
    }

    [[nodiscard]] QString definedRawOr(const QString &fallback) const
    {
        return hasDefined ? definedRaw : fallback;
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

    static ResolveSegmentSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ResolveSegmentSpec spec;
        spec.hasAmount = ability.has(QStringLiteral("Amount"));
        spec.hasClearNotedCardsFor = ability.has(QStringLiteral("ClearNotedCardsFor"));
        spec.clearNotedCardsForRaw = ability.param(QStringLiteral("ClearNotedCardsFor"));
        spec.hasConditionCheckSVar = ability.has(QStringLiteral("ConditionCheckSVar"));
        spec.conditionCheckSVar = ability.param(QStringLiteral("ConditionCheckSVar")).trimmed();
        spec.hasConniveStage = ability.has(QStringLiteral("ConniveStage"));
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.forgetObjects = ability.param(QStringLiteral("ForgetObjects")).trimmed();
        spec.hasImprintCards = ability.has(QStringLiteral("ImprintCards"));
        spec.imprintCards = ability.param(QStringLiteral("ImprintCards")).trimmed();
        spec.hasCardsNotedFor = ability.has(QStringLiteral("NoteCardsFor"));
        spec.cardsNotedFor = ability.param(QStringLiteral("NoteCardsFor")).trimmed();
        spec.hasNumCards = ability.has(QStringLiteral("NumCards"));
        spec.numCards = ability.param(QStringLiteral("NumCards"), QStringLiteral("1")).trimmed().toInt();
        spec.hasOptionalLateDescription = ability.has(QStringLiteral("OptionalLateDescription"));
        spec.hasOrOtherConditionSVarCompare = ability.has(QStringLiteral("OrOtherConditionSVarCompare"));
        spec.rememberAll = ability.param(QStringLiteral("RememberAll")).trimmed();
        spec.rememberDiscarded = saysTrue(ability.param(QStringLiteral("RememberDiscarded")));
        spec.rememberManifested = saysTrue(ability.param(QStringLiteral("RememberManifested")));
        spec.hasRememberObjects = ability.has(QStringLiteral("RememberObjects"));
        spec.rememberObjectsRaw = ability.param(QStringLiteral("RememberObjects"));
        spec.rememberObjects = spec.rememberObjectsRaw.trimmed();
        spec.rememberZone = ability.param(QStringLiteral("RememberZone")).trimmed();
        spec.sacValidRaw = ability.param(QStringLiteral("SacValid"));
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        spec.spellDescription = spec.spellDescriptionRaw.trimmed();
        spec.hasTurnUpStage = ability.has(QStringLiteral("TurnUpStage"));
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.hasValidCard = ability.has(QStringLiteral("ValidCard"));
        spec.validPlayerRaw = ability.param(QStringLiteral("ValidPlayer"));
        spec.choosesFromGraveyard = ability.api == QLatin1String("ChooseCard") &&
                                    ability.param(QStringLiteral("ChoiceZone")).trimmed() == QLatin1String("Graveyard");
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.dropNotedForRaw = ability.param(QStringLiteral("__DropNotedFor"));
        spec.hasChoicePrompt = ability.has(QStringLiteral("ChoicePrompt"));
        spec.choicePromptRaw = ability.param(QStringLiteral("ChoicePrompt"));
        spec.choicesComma = ability.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        spec.clearImprinted = saysTrue(ability.param(QStringLiteral("ClearImprinted")));
        spec.clearNamedCard = saysTrue(ability.param(QStringLiteral("ClearNamedCard")));
        spec.clearRemembered = saysTrue(ability.param(QStringLiteral("ClearRemembered")));
        spec.hasConditionDefined = ability.has(QStringLiteral("ConditionDefined"));
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.emptyRememberedRaw = ability.param(QStringLiteral("EmptyRemembered")) == QLatin1String("True");
        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.rememberTokens = saysTrue(ability.param(QStringLiteral("RememberTokens")));
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasTempRemember = ability.has(QStringLiteral("TempRemember"));
        return spec;
    }

    static std::shared_ptr<const ResolveSegmentSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ResolveSegmentSpec>(ability, &ResolveSegmentSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RESOLVE_SEGMENT_SPEC_H
