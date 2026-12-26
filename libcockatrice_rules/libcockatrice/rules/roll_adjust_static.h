// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ROLL_ADJUST_STATIC_H
#define COCKATRICE_RULES_ROLL_ADJUST_STATIC_H

#include "card_script.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace rules
{

/// The key a `ModsLimit$ 1` line counts its use under in the holder's activation counts (above any `A:` index).
constexpr int rollAdjustActivationKey()
{
    return 1000001;
}

/**
 * `S:Mode$ RollDiceIncrement | Cost$ <cost> | ValidPlayer$ You [| ModsLimit$ 1]`: after the holder's controller rolls
 * a die, they may pay the cost to raise or lower that result by 1 (Xenosquirrels: remove a +1/+1 counter from it;
 * Night Shift of the Living Dead: pay 1 life, once each turn). Only those two costs, only `ValidPlayer$ You`, and only
 * a limit of 1 are read; anything else keeps the card manual.
 */
struct RollAdjustStatic
{
    enum Cost
    {
        NoCost,
        RemoveCounter, ///< `SubCounter<1/P1P1>`: a +1/+1 counter off the holder
        PayLife,       ///< `PayLife<1>`
    };

    bool present = false; ///< the line is a `Mode$ RollDiceIncrement` one
    Cost cost = NoCost;
    bool oncePerTurn = false; ///< `ModsLimit$ 1`
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static RollAdjustStatic parse(const ScriptAbility &ability)
    {
        RollAdjustStatic result;
        if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
            ability.api != QLatin1String("RollDiceIncrement")) {
            return result;
        }
        result.present = true;
        const QString costText = ability.param(QStringLiteral("Cost")).trimmed();
        if (costText == QLatin1String("SubCounter<1/P1P1>")) {
            result.cost = RemoveCounter;
        } else if (costText == QLatin1String("PayLife<1>")) {
            result.cost = PayLife;
        } else {
            result.reasons.append(QStringLiteral("static-param:RollDiceIncrement.Cost"));
        }
        if (ability.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
            result.reasons.append(QStringLiteral("static-param:RollDiceIncrement.ValidPlayer"));
        }
        if (ability.has(QStringLiteral("ModsLimit"))) {
            if (ability.param(QStringLiteral("ModsLimit")).trimmed() == QLatin1String("1")) {
                result.oncePerTurn = true;
            } else {
                result.reasons.append(QStringLiteral("static-param:RollDiceIncrement.ModsLimit"));
            }
        }
        static const QSet<QString> allowed = {"Cost", "ValidPlayer", "ModsLimit"};
        for (const auto &[key, value] : ability.params) {
            if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key)) {
                continue;
            }
            result.reasons.append(QStringLiteral("static-param:RollDiceIncrement.") + key);
        }
        return result;
    }
};

} // namespace rules

#endif
