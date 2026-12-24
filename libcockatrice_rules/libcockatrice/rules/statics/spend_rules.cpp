// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../restricted_mana.h"
#include "static_checks.h"

#include <QSet>

namespace rules
{
namespace statics
{

/// A spell's own spend rule (ManaRestriction), a RaiseTo SetCost and a Devotion bonus.
bool checkSpendRules(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.kind != QLatin1String("Mode")) {
        return false;
    }
    static const QSet<QString> descriptive = {"Mode", "Description", "Secondary", "StackDescription", "Condition"};
    auto otherParams = [&](const QSet<QString> &allowed, const QString &family) {
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            if (!allowed.contains(key) && !descriptive.contains(key) && !key.startsWith(QLatin1String("AI")) &&
                !key.endsWith(QLatin1String("Description"))) {
                reasons.append(family + QStringLiteral(":param:") + key);
            }
        }
    };
    if (ability.api == QLatin1String("ManaRestriction")) {
        // ManaRestriction: the auto-payer taps only the sources the rule allows (ManaTapper::sources); mana already
        // floating has no recorded source, so it is never spent on such a spell automatically.
        otherParams({"ValidSource", "InvertValidSource", "EffectZone"}, QStringLiteral("static:ManaRestriction"));
        const SpendSourceRule rule = SpendSourceRule::parse(
            ability.param(QStringLiteral("ValidSource")),
            ability.param(QStringLiteral("InvertValidSource")).trimmed() == QLatin1String("True"),
            ability.param(QStringLiteral("EffectZone")));
        for (const QString &why : rule.reasons) {
            reasons.append(QStringLiteral("static:ManaRestriction:") + why);
        }
        return true;
    }
    if (ability.api == QLatin1String("SetCost")) {
        // SetCost RaiseTo: "each spell that would cost less than N costs N". The pricing pass (considerCostStatic)
        // declines to price a spell the line may cover, so the payer pays it by hand; no other form is read.
        otherParams({"ValidCard", "Type", "Amount", "RaiseTo", "IsPresent", "PresentZone", "PresentCompare",
                     "Activator", "EffectZone"},
                    QStringLiteral("static:SetCost"));
        bool ok = false;
        ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (!ok) {
            reasons.append(QStringLiteral("static:SetCost:amount"));
        }
        if (ability.param(QStringLiteral("RaiseTo")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("static:SetCost:not-raise-to"));
        }
        if (ability.param(QStringLiteral("Type")).trimmed() != QLatin1String("Spell")) {
            reasons.append(QStringLiteral("static:SetCost:type"));
        }
        return true;
    }
    if (ability.api == QLatin1String("Devotion")) {
        // Devotion: "your devotion to each colour is increased by one". Count$Devotion adds one per permanent of the
        // counting player that carries the line (CardFacts::devotionBonus).
        otherParams({"ValidPlayer", "EffectZone"}, QStringLiteral("static:Devotion"));
        if (ability.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
            reasons.append(QStringLiteral("static:Devotion:player"));
        }
        if (ability.has(QStringLiteral("EffectZone")) &&
            ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("static:Devotion:zone"));
        }
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
