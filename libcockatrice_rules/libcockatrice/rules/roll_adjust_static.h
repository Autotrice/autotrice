// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ROLL_ADJUST_STATIC_H
#define COCKATRICE_RULES_ROLL_ADJUST_STATIC_H

#include "card_script.h"
#include "script_support.h"

#include <QMap>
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

/// The keyword prefix an older Forge writes this ability under (`K:After you roll a die, you may ...`).
inline bool isRollAdjustKeyword(const QString &keyword)
{
    return keyword.trimmed().startsWith(QLatin1String("After you roll a die, "));
}

/**
 * The `Mode$ RollDiceIncrement` line a `K:After you roll a die, ...` keyword stands for, read from its SVars:
 * `RollModifyCost` is the Cost$, `RollModificationsLimit` is ModsLimit$ (`None` means unlimited) and `ModsThisTurn`
 * must be the `Number$0` counter. A missing or malformed SVar is written through as a value parse() refuses, so the
 * card stays manual the same way a bad `S:` line does.
 */
inline QString rollAdjustKeywordStaticText(const QString &keyword, const QMap<QString, QString> &svars)
{
    const auto value = [&](const char *name) {
        QString text = svars.value(QString::fromLatin1(name)).trimmed();
        text.replace(QLatin1Char('|'), QLatin1Char('?')); // never let an SVar add a parameter
        return text.isEmpty() ? QStringLiteral("Missing") : text;
    };
    QString text = QStringLiteral("Mode$ RollDiceIncrement | Cost$ %1 | ValidPlayer$ You").arg(value("RollModifyCost"));
    const QString limit = value("RollModificationsLimit");
    if (limit != QLatin1String("None")) {
        text += QStringLiteral(" | ModsLimit$ ") + limit;
    }
    if (svars.value(QStringLiteral("ModsThisTurn")).trimmed() != QLatin1String("Number$0")) {
        text += QStringLiteral(" | ModsThisTurn$ Malformed");
    }
    QString description = keyword.trimmed();
    description.replace(QLatin1Char('|'), QLatin1Char('?'));
    return text + QStringLiteral(" | Description$ ") + description;
}

/**
 * `S:Mode$ RollDiceIncrement | Cost$ <cost> | ValidPlayer$ You [| ModsLimit$ 1]`, or the `K:After you roll a die, ...`
 * keyword with `RollModifyCost` / `RollModificationsLimit` SVars that CardScript::parse rewrites into that line: after
 * the holder's controller rolls a die, they may pay the cost to raise or lower that result by 1 (Xenosquirrels: remove
 * a +1/+1 counter from it; Night Shift of the Living Dead: pay 1 life, once each turn). Only those two costs, only
 * `ValidPlayer$ You`, and only a limit of 1 are read; anything else keeps the card manual.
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
