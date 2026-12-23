// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "land_play_static.h"

#include "script_support.h"

#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{
/// Takes `attackedWithCreaturesThisTurn` off a player-term text and says whether it was there. The shared PlayerTerm
/// reader keeps to the player words (and withMoreLandsThanYou), so the attack restriction is this static's own.
bool takeAttackedWithCreatures(QString &text)
{
    static const QString prop = QStringLiteral("attackedWithCreaturesThisTurn");
    if (!text.contains(prop)) {
        return false;
    }
    text.remove(prop);
    text.replace(QStringLiteral("++"), QStringLiteral("+"));
    text.replace(QStringLiteral(".+"), QStringLiteral("+"));
    while (text.endsWith(QLatin1Char('.')) || text.endsWith(QLatin1Char('+'))) {
        text.chop(1);
    }
    return true;
}
} // namespace

LandPlayStatic LandPlayStatic::parseForbid(const ScriptAbility &ability)
{
    LandPlayStatic result;
    result.present = true;
    result.forbids = true;
    static const QSet<QString> allowed = {"Player", "EffectZone"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (key == QLatin1String("Mode") || isIgnoredParam(key) || key == QLatin1String("Secondary") ||
            key == QLatin1String("Origin") || allowed.contains(key) || StaticCondition::isGateKey(key)) {
            continue;
        }
        // ValidCard$ (a set or a chosen name) is not read: the static stays manual.
        result.reasons.append(QStringLiteral("static-param:CantPlayLand.") + key);
    }
    // Origin$ names the zone the play is forbidden from, as one Forge zone word ("All": any zone).
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    if (!origin.isEmpty()) {
        static const QStringList zones = {"Hand",        "Graveyard", "Exile",   "Library",
                                          "Battlefield", "Stack",     "Command", "All"};
        const auto it = std::find_if(zones.cbegin(), zones.cend(), [&origin](const QString &zone) {
            return origin.compare(zone, Qt::CaseInsensitive) == 0;
        });
        if (it == zones.cend()) {
            // A word the server cannot match (a list, or a zone no play comes from) stays manual.
            result.reasons.append(QStringLiteral("static-param:CantPlayLand.Origin"));
        } else if (*it != QLatin1String("All")) {
            result.originZone = *it;
        }
    }
    result.condition = StaticCondition::parseParams(ability);
    result.reasons.append(result.condition.reasons);
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield")) {
        result.reasons.append(QStringLiteral("zone:CantPlayLand.EffectZone.") + zone);
    }
    // No Player$ names every player ("Players can't play lands.").
    QString who = ability.param(QStringLiteral("Player"), QStringLiteral("Player")).trimmed();
    result.attackedWithCreaturesThisTurn = takeAttackedWithCreatures(who);
    if (who == QLatin1String("Player.IsRemembered")) {
        // The players an Effect remembered: everyone at parse time, narrowed by the remembered set when the server
        // counts the plays. A printed static has no such set, so it keeps the reason (forEffect drops it).
        result.rememberedPlayer = true;
        result.reasons.append(QStringLiteral("static-param:CantPlayLand.Player.IsRemembered"));
        result.target = ValidSelector::parsePlayerTerm(QStringLiteral("Player"));
    } else {
        result.target = ValidSelector::parsePlayerTerm(who);
    }
    if (!result.target.isSupported()) {
        result.reasons.append(QStringLiteral("valid:") + who);
    }
    return result;
}

LandPlayStatic LandPlayStatic::forEffect(const ScriptAbility &ability)
{
    LandPlayStatic out = parse(ability);
    if (out.rememberedPlayer) {
        out.reasons.removeAll(QStringLiteral("static-param:CantPlayLand.Player.IsRemembered"));
    }
    return out;
}

LandPlayStatic LandPlayStatic::parse(const ScriptAbility &ability)
{
    LandPlayStatic result;
    if (ability.isValid() && ability.kind == QLatin1String("Mode") && ability.api == QLatin1String("CantPlayLand")) {
        return parseForbid(ability);
    }
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("AdjustLandPlays"))) {
        return result;
    }
    result.present = true;
    const QString raw = ability.param(QStringLiteral("AdjustLandPlays")).trimmed();
    if (raw == QLatin1String("Unlimited")) {
        result.unlimited = true;
    } else {
        bool ok = false;
        const int n = raw.toInt(&ok);
        if (ok && n >= 0) {
            result.extra = n;
        } else {
            result.reasons.append(QStringLiteral("land-plays:amount.") + raw);
        }
    }

    static const QSet<QString> allowed = {"Affected", "EffectZone", "AdjustLandPlays"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key)) {
            continue;
        }
        result.reasons.append(QStringLiteral("static-param:Continuous.") + key);
    }
    result.condition = StaticCondition::parseParams(ability);
    result.reasons.append(result.condition.reasons);
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone == QLatin1String("Command")) {
        // A conspiracy in the command zone: the server reads the command zone for this static too.
        result.commandZone = true;
    } else if (zone != QLatin1String("Battlefield")) {
        result.reasons.append(QStringLiteral("zone:Continuous.EffectZone.") + zone);
    }
    QString affected = ability.param(QStringLiteral("Affected")).trimmed();
    result.attackedWithCreaturesThisTurn = takeAttackedWithCreatures(affected);
    result.target = ValidSelector::parsePlayerTerm(affected);
    if (!result.target.isSupported()) {
        result.reasons.append(QStringLiteral("valid:") + affected);
    }
    return result;
}

} // namespace rules
