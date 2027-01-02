// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_REPLACEMENT_BODY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_REPLACEMENT_BODY_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the replacement-body link keys read by `replacement_body.cpp`.
struct ReplacementBodySpec
{
    bool hasChoicePrompt = false;
    QString choicePromptRaw;
    bool hasChoiceTitle = false;
    QString choiceTitleRaw;
    QString choicesRaw;
    QString choices;
    bool clearRemembered = false;
    bool hasConditionCheckSVar = false;
    QString conditionPresent;
    QString counterType;
    QString damageSource;
    bool hasDefined = false;
    QString defined;
    bool hasDefinedPlayer = false;
    QString destination;
    QString origin;
    bool rememberChosen = false;
    bool hasRememberDrawn = false;
    bool rememberRemoved = false;
    QString sacValid;
    QString subAbility;
    bool hasValidTgts = false;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;
    QString firstUnsupportedDrawKey;
    QString firstUnsupportedChoiceKey;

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
        return hasDefined ? defined : fallback;
    }

    [[nodiscard]] QString spellDescriptionOr(const QString &fallback) const
    {
        return hasSpellDescription ? spellDescriptionRaw : fallback;
    }

    static ReplacementBodySpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ReplacementBodySpec spec;
        spec.hasChoicePrompt = ability.has(QStringLiteral("ChoicePrompt"));
        spec.choicePromptRaw = ability.param(QStringLiteral("ChoicePrompt"));
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        spec.choiceTitleRaw = ability.param(QStringLiteral("ChoiceTitle"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.choices = spec.choicesRaw.trimmed();
        spec.clearRemembered = saysTrue(ability.param(QStringLiteral("ClearRemembered")));
        spec.hasConditionCheckSVar = ability.has(QStringLiteral("ConditionCheckSVar"));
        spec.conditionPresent = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.damageSource = ability.param(QStringLiteral("DamageSource")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.rememberChosen = saysTrue(ability.param(QStringLiteral("RememberChosen")));
        spec.hasRememberDrawn = ability.has(QStringLiteral("RememberDrawn"));
        spec.rememberRemoved = saysTrue(ability.param(QStringLiteral("RememberRemoved")));
        spec.sacValid = ability.param(QStringLiteral("SacValid")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        for (const char *key : {"OptionalDecider", "Upto", "Reveal"}) {
            const QString name = QString::fromLatin1(key);
            if (ability.has(name)) {
                spec.firstUnsupportedDrawKey = name;
                break;
            }
        }
        for (const char *key : {"Random", "ChooseSubAbility", "CantChooseSubAbility"}) {
            const QString name = QString::fromLatin1(key);
            if (ability.has(name)) {
                spec.firstUnsupportedChoiceKey = name;
                break;
            }
        }
        return spec;
    }

    static std::shared_ptr<const ReplacementBodySpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ReplacementBodySpec>(ability, &ReplacementBodySpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_REPLACEMENT_BODY_SPEC_H
