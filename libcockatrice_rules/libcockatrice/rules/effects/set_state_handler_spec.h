// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SET_STATE_HANDLER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_SET_STATE_HANDLER_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of `SetState` / `UnlockDoor` / `Meld` link keys read by `set_state_handler.cpp`.
struct SetStateHandlerSpec
{
    QString choiceTitle;
    bool hasChoices = false;
    QString choices;
    QString mode;
    bool optional = false;
    QString secondaryType;
    bool targetMinIsInt = false;
    bool hasTurnUpStage = false;
    int turnUpStage = 0;
    int turnUpCtrl = 0;

    static SetStateHandlerSpec parse(const ScriptAbility &ability)
    {
        SetStateHandlerSpec spec;
        spec.choiceTitle = ability.param(QStringLiteral("ChoiceTitle")).trimmed();
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.choices = ability.param(QStringLiteral("Choices")).trimmed();
        spec.mode = ability.param(QStringLiteral("Mode")).trimmed();
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        spec.secondaryType = ability.param(QStringLiteral("SecondaryType")).trimmed();
        // Preserve existing behavior: checks whether TargetMin$ parses as an int.
        ability.param(QStringLiteral("TargetMin")).trimmed().toInt(&spec.targetMinIsInt);
        spec.hasTurnUpStage = ability.has(QStringLiteral("TurnUpStage"));
        spec.turnUpStage = ability.param(QStringLiteral("TurnUpStage")).toInt();
        spec.turnUpCtrl = ability.param(QStringLiteral("TurnUpCtrl")).toInt();
        return spec;
    }

    static std::shared_ptr<const SetStateHandlerSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<SetStateHandlerSpec>(ability, &SetStateHandlerSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_SET_STATE_HANDLER_SPEC_H
