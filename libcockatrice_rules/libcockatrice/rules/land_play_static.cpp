// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "land_play_static.h"

#include "refusal_reason.h"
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
    const QStringList modes = ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const bool combined = modes.size() > 1;
    // COMBINED-STATIC: a `Continuous`-led line (`Continuous,CantPlayLand,CantBeCast`) hosts one static per mode; the
    // Continuous part's Affected$ belongs to it, and the cast part reads Caster$ / IgnoreEffectCost$ itself.
    const bool hosted = combined && modes.contains(QLatin1String("Continuous"));
    static const QSet<QString> allowed = {"Player", "EffectZone"};
    for (const auto &[key, value] : ability.params) {
        if (key == QLatin1String("Mode") || isIgnoredParam(key) || key == QLatin1String("Secondary") ||
            key == QLatin1String("Origin") || allowed.contains(key) || StaticCondition::isGateKey(key, ability)) {
            continue;
        }
        if (key == QLatin1String("ValidCard")) {
            // The card a land play puts on the battlefield is a land, so a selector that certainly matches one does
            // not narrow this forbid. One that may not (a set, a chosen name) stays manual.
            const ValidSelector card = ValidSelector::parse(value.trimmed());
            for (const QString &why : card.unsupported) {
                result.reasons.append(QStringLiteral("selector:") + why);
            }
            if (card.isSupported() && value.trimmed() == QLatin1String("Card.NamedCard")) {
                result.namedCardOnly = true;
                result.namedCard = card;
                result.reasons.append(QStringLiteral("valid:") + value.trimmed());
            } else if (card.isSupported()) {
                CardFacts land;
                land.typesKnown = true;
                land.types = {QStringLiteral("Land")};
                if (card.matches(land) != Match::Yes) {
                    // PLAYED-LAND-FILTER: a selector over the played land's own facts (and the board's names) is
                    // judged against that land; one that reads the host (a chosen name, Self, ...) stays manual.
                    static const QStringList hostWords = {"Named",     "Self",     "Chosen", "Remembered", "Imprinted",
                                                          "Enchanted", "Equipped", "Exiled", "Targeted"};
                    const bool readsHost = std::any_of(hostWords.cbegin(), hostWords.cend(),
                                                       [&value](const QString &w) { return value.contains(w); });
                    if (!readsHost && !value.contains(QLatin1Char(',')) && card.matches(land) != Match::No) {
                        result.filtered = true;
                        result.playedFilter = card;
                    } else {
                        result.reasons.append(QStringLiteral("valid:") + value.trimmed());
                    }
                }
            }
            continue;
        }
        if (hosted && key == QLatin1String("IgnoreEffectCost")) {
            result.reasons.append(QStringLiteral("param:Continuous.IgnoreEffectCost"));
            continue;
        }
        if (hosted && (key == QLatin1String("Affected") || key == QLatin1String("Caster"))) {
            continue; // the Continuous part's Affected$, or the CastRestriction part's keys
        }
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
    // No Player$ names every player ("Players can't play lands."). A combined line may also write Affected$ (Damping
    // Engine writes both, the same word).
    QString who = ability.param(QStringLiteral("Player")).trimmed();
    if (who.isEmpty() && hosted) {
        who = ability.param(QStringLiteral("Affected")).trimmed();
    }
    if (who.isEmpty()) {
        who = QStringLiteral("Player");
    }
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

LandPlayStatic LandPlayStatic::forEffect(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    LandPlayStatic out = parse(ability, svars);
    if (out.rememberedPlayer) {
        settle(out.reasons, RefusalReason::fromLegacy(QStringLiteral("static-param:CantPlayLand.Player.IsRemembered")));
    }
    if (out.namedCardOnly) {
        // The Effect holds the name its spell chose; the server matches the played land against it.
        settle(out.reasons, RefusalReason::fromLegacy(QStringLiteral("valid:Card.NamedCard")));
    }
    return out;
}

LandPlayStatic LandPlayStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    LandPlayStatic result;
    if (ability.isValid() && ability.kind == QLatin1String("Mode") &&
        ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(QLatin1String("CantPlayLand"))) {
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
        } else if (svars && svars->value(raw).trimmed() == QLatin1String("Count$ChosenNumber")) {
            result.chosenAmount = true;
        } else {
            result.reasons.append(QStringLiteral("land-plays:amount.") + raw);
        }
    }

    static const QSet<QString> allowed = {"Affected", "EffectZone", "AdjustLandPlays"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key, ability)) {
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
