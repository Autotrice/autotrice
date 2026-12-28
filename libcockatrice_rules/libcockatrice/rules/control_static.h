// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONTROL_STATIC_H
#define COCKATRICE_RULES_CONTROL_STATIC_H

#include "control_spec.h"

#include <QMap>
#include <QString>

namespace rules
{

/// CONT-GRANTS-3: whether the server runs this `S:Mode$ Continuous | GainControl$ ...` line: the controller of the
/// aura or equipment (`GainControl$ You`) takes the permanent it is attached to (`AffectedDefined$ Enchanted` or
/// `Equipped`), optionally narrowed by `Affected$`. Server_ControlStatics reads the same predicate.
inline bool controlStaticRuns(const ControlSpec &spec)
{
    return spec.api == ControlSpec::Api::Static && spec.reasons.isEmpty() &&
           (spec.newController == QLatin1String("You") || spec.newController == QLatin1String("Player.isMonarch")) &&
           (spec.affectedDefined == QLatin1String("Enchanted") || spec.affectedDefined == QLatin1String("Equipped"));
}

/// GARLAND: the SVar value the monarch gate of an Effect-hosted `GainControl$ You` reads: "the remembered player is the
/// monarch" (`Count` of the remembered players that have the monarch designation).
inline bool isRememberedMonarchCount(const QString &value)
{
    return value.trimmed() == QLatin1String("PlayerCountRememberedPlayer$HasPropertyisMonarch");
}

/// GARLAND: the comparisons that read "the count is 1" of a 0-or-1 count (Forge's script writes `EQ1`).
inline bool isMonarchCompare(const QString &value)
{
    return value == QLatin1String("GE1") || value == QLatin1String("EQ1");
}

/// GARLAND: whether @p line (an SVar an Effect's `StaticAbilities$` names) is exactly `Mode$ Continuous |
/// GainControl$ You | Affected$ Card.IsImprinted | CheckSVar$ <X> | SVarCompare$ GE1` or `EQ1` (the count is 0 or 1)
/// with X "the remembered player is the monarch". The Effect holds the creature while that player is the monarch; the
/// server (syncControlStatics) reads the same predicate, so the two never disagree about which lines run. Nothing else
/// on the line is accepted.
inline bool effectMonarchControlRuns(const ScriptAbility &line, const QMap<QString, QString> &svars)
{
    if (line.api != QLatin1String("Continuous") ||
        line.param(QStringLiteral("GainControl")).trimmed() != QLatin1String("You") ||
        line.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.IsImprinted") ||
        !isMonarchCompare(line.param(QStringLiteral("SVarCompare")).trimmed()) ||
        !isRememberedMonarchCount(svars.value(line.param(QStringLiteral("CheckSVar")).trimmed()))) {
        return false;
    }
    for (const auto &param : line.params) {
        const QString &key = param.first;
        if (key != QLatin1String("Mode") && key != QLatin1String("GainControl") && key != QLatin1String("Affected") &&
            key != QLatin1String("CheckSVar") && key != QLatin1String("SVarCompare") &&
            key != QLatin1String("Description")) {
            return false;
        }
    }
    return true;
}

/// GARLAND: whether the trigger SVar @p name of an Effect is the end condition of that gate: `Mode$ Always |
/// CheckSVar$ <X> | SVarCompare$ EQ0 | Execute$ <the Effect exiles itself> | Static$ True`. The server does not run it
/// as a trigger: an Effect whose gate fails is dropped (syncControlStatics). Any other Always line is not this one.
bool effectMonarchGateEnds(const QMap<QString, QString> &svars, const QString &name);

} // namespace rules

#endif
