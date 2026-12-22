// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../cost_modifier.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// ReduceCost / RaiseCost (COST-S1).
bool checkCostModifier(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    // COST-S1: ReduceCost / RaiseCost are priced by the server when it plans a payment (CostPayer); one it can
    // read is supported, one it can't stays manual with the part that is unreadable.
    if (CostModifier::isCostModifier(ability)) {
        const QStringList why = CostModifier::staticReasons(ability, face.svars);
        if (why.isEmpty()) {
            return true;
        }
        for (const QString &reason : why) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
