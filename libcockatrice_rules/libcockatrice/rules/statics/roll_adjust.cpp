// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../roll_adjust_static.h"

namespace rules
{
namespace statics
{

/// Mode$ RollDiceIncrement: the roll resolver offers the adjustment after the holder's controller rolls a die.
bool checkRollAdjust(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.api != QLatin1String("RollDiceIncrement")) {
        return false;
    }
    for (const QString &reason : RollAdjustStatic::parse(ability).reasons) {
        reasons.append(QStringLiteral("static:RollDiceIncrement:") + reason);
    }
    return true;
}

} // namespace statics
} // namespace rules
