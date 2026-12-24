// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "cant_attach.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

CantAttachStatic CantAttachStatic::parse(const ScriptAbility &ability)
{
    CantAttachStatic out;
    if (ability.api != QLatin1String("CantAttach")) {
        return out;
    }
    out.present = true;

    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "EffectZone", "ValidCard", "Target"};
    static const QSet<QString> conditionKeys = {"Condition", "CheckSVar",      "SVarCompare",
                                                "IsPresent", "PresentCompare", "PresentZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key) && !conditionKeys.contains(key) && key != QLatin1String("ValidCardToTarget")) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    const QString effectZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (effectZone != QLatin1String("Battlefield")) {
        out.reasons.append(QStringLiteral("zone:") + effectZone);
    }

    auto read = [&](const QString &key, ValidSelector &selector, bool &has, const QString &prefix) {
        if (!ability.has(key)) {
            return;
        }
        has = true;
        selector = ValidSelector::parse(ability.param(key));
        for (const QString &why : selector.unsupported) {
            out.reasons.append(prefix + why);
        }
    };
    read(QStringLiteral("ValidCard"), out.card, out.hasCard, QStringLiteral("card:"));
    read(QStringLiteral("Target"), out.target, out.hasTarget, QStringLiteral("target:"));
    read(QStringLiteral("ValidCardToTarget"), out.cardToTarget, out.hasCardToTarget, QStringLiteral("card_to_target:"));
    if (out.hasCardToTarget) {
        // Forge judges it only while an Aura is being cast at the permanent; the server doesn't tell that apart.
        out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidCardToTarget")));
    }

    out.condition = StaticCondition::parseParams(ability);
    out.reasons.append(out.condition.reasons);
    out.reasons.removeDuplicates();
    return out;
}

} // namespace rules
