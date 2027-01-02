// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DICE_PARAMS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DICE_PARAMS_SPEC_H

#include "../card_script.h"
#include "../dice_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed auxiliary/runtime link fields for `RollDice`, `FlipCoin`, and `StoreSVar`, shared by
/// `rules/effects/dice.cpp` and `dice_handler.cpp` (complementing `rules::DiceSpec`).
struct DiceParamsSpec
{
    QString resultSVar;
    QString chosenSVar;
    QString otherSVar;
    bool evenOddResults = false;
    bool differentResults = false;
    bool maxRollsResults = false;
    bool noteDoubles = false;
    bool noCall = false;

    QString svarName;
    QString type;
    QString expression;

    QString rolled;
    QString rolledStore;
    bool hasRolledDice = false;
    QString rolledDice;
    QString rolledKept;
    QString rolledHighest;
    QString rolledBasePt;
    QString rolledHost;
    QString rolledReroll;

    static DiceParamsSpec parse(const ScriptAbility &ability)
    {
        DiceParamsSpec spec;
        spec.resultSVar = ability.param(QStringLiteral("ResultSVar")).trimmed();
        spec.chosenSVar = ability.param(QStringLiteral("ChosenSVar")).trimmed();
        spec.otherSVar = ability.param(QStringLiteral("OtherSVar")).trimmed();
        spec.evenOddResults = ability.param(QStringLiteral("EvenOddResults")).trimmed() == QLatin1String("True");
        spec.differentResults = ability.param(QStringLiteral("DifferentResults")).trimmed() == QLatin1String("True");
        spec.maxRollsResults = ability.param(QStringLiteral("MaxRollsResults")).trimmed() == QLatin1String("True");
        spec.noteDoubles = ability.param(QStringLiteral("NoteDoubles")).trimmed() == QLatin1String("True");
        spec.noCall = ability.param(QStringLiteral("NoCall")).trimmed() == QLatin1String("True");

        spec.svarName = ability.param(QStringLiteral("SVar")).trimmed();
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        spec.expression = ability.param(QStringLiteral("Expression")).trimmed();

        spec.rolled = ability.param(rolledParam());
        spec.rolledStore = ability.param(rolledStoreParam());
        spec.hasRolledDice = ability.has(rolledDiceParam());
        if (spec.hasRolledDice) {
            spec.rolledDice = ability.param(rolledDiceParam());
        }
        spec.rolledKept = ability.param(rolledKeptParam());
        spec.rolledHighest = ability.param(rolledHighestParam());
        spec.rolledBasePt = ability.param(rolledBasePtParam());
        spec.rolledHost = ability.param(rolledHostParam());
        spec.rolledReroll = ability.param(rolledRerollParam());
        return spec;
    }

    static std::shared_ptr<const DiceParamsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DiceParamsSpec>(ability, &DiceParamsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DICE_PARAMS_SPEC_H
