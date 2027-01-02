// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TAP_UNTAP_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TAP_UNTAP_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Tap` / `Untap` / `Crew` link read by `tap_untap_handler.cpp`.
struct TapUntapSpec
{
    bool hasCardChoices = false;
    QString cardChoicesRaw;
    bool hasChoiceAmount = false;
    bool choiceAmountOk = false;
    int choiceAmount = 0;
    bool choiceExactly = false;
    bool hasChoicePrompt = false;
    QString choicePromptRaw;
    bool crewPowerOk = false;
    int crewPower = 0;
    bool hasDefined = false;
    QString defined;
    bool hasRememberTapped = false;
    bool rememberTapped = false;
    QString tapper;
    bool untapExactly = false;
    bool hasUntapType = false;
    QString untapType;
    bool hasValidTgts = false;

    [[nodiscard]] QString choicePromptOr(const QString &fallback) const
    {
        return hasChoicePrompt ? choicePromptRaw : fallback;
    }

    static TapUntapSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        TapUntapSpec spec;
        spec.hasCardChoices = ability.has(QStringLiteral("CardChoices"));
        spec.cardChoicesRaw = ability.param(QStringLiteral("CardChoices"));
        spec.hasChoiceAmount = ability.has(QStringLiteral("ChoiceAmount"));
        spec.choiceAmount = ability.param(QStringLiteral("ChoiceAmount")).trimmed().toInt(&spec.choiceAmountOk);
        spec.choiceExactly = saysTrue(ability.param(QStringLiteral("ChoiceExactly")));
        spec.hasChoicePrompt = ability.has(QStringLiteral("ChoicePrompt"));
        spec.choicePromptRaw = ability.param(QStringLiteral("ChoicePrompt"));
        spec.crewPower = ability.param(QStringLiteral("CrewPower")).trimmed().toInt(&spec.crewPowerOk);
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasRememberTapped = ability.has(QStringLiteral("RememberTapped"));
        spec.rememberTapped = saysTrue(ability.param(QStringLiteral("RememberTapped")));
        spec.tapper = ability.param(QStringLiteral("Tapper")).trimmed();
        spec.untapExactly = saysTrue(ability.param(QStringLiteral("UntapExactly")));
        spec.hasUntapType = ability.has(QStringLiteral("UntapType"));
        spec.untapType = ability.param(QStringLiteral("UntapType")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const TapUntapSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<TapUntapSpec>(ability, &TapUntapSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TAP_UNTAP_SPEC_H
