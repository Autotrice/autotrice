// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cant_regenerate.h"

#include <QSet>

namespace rules
{

CantRegenerateStatic CantRegenerateStatic::parse(const ScriptAbility &ability)
{
    CantRegenerateStatic out;
    if (ability.api != QLatin1String("CantRegenerate")) {
        return out;
    }
    out.present = true;

    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "EffectZone", "ValidCard"};
    static const QSet<QString> conditionKeys = {"Condition", "CheckSVar",      "SVarCompare",
                                                "IsPresent", "PresentCompare", "PresentZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !conditionKeys.contains(key) && !key.startsWith(QLatin1String("AI"))) {
            out.reasons.append(QStringLiteral("param:") + key);
        }
    }
    const QString effectZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (effectZone != QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("zone:") + effectZone);
    }
    if (ability.has(QStringLiteral("ValidCard"))) {
        out.hasCard = true;
        out.card = ValidSelector::parse(ability.param(QStringLiteral("ValidCard")));
        for (const QString &why : out.card.unsupported) {
            out.reasons.append(QStringLiteral("card:") + why);
        }
    }
    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

} // namespace rules
