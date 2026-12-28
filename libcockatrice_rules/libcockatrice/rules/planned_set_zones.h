// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PLANNED_SET_ZONES_H
#define COCKATRICE_RULES_PLANNED_SET_ZONES_H

#include "card_script.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <utility>

namespace rules
{

/**
 * REPEAT-PLAN: where one planned pass of a `Repeat` leaves its Remembered and Imprinted sets, as far as its links (and
 * the chains nested in them) say. Shared by the support check (effects/repeat.cpp) and the resolver's expand step
 * (game/effects/repeat_expand.cpp) so the two cannot drift.
 *
 * Only a key that is really set produces: a `RememberChanged$ False` (or `Imprint$ False`) does nothing, as the
 * resolver reads it. A link that remembers with no destination may put the set anywhere, so it makes the set mixed
 * ("?") instead of keeping the zone remembered so far. `ForgetOtherRemembered$` starts the remembered set over
 * before the link's own remembers merge in (only they stay), `ForgetChanged$` after them (the moved cards are
 * dropped); either way later links merge into the reset set, as after a `Cleanup$ ClearRemembered`. The destination
 * is the single zone `DestinationZone$` / `Destination$` / `DestinationZone2$` name: a split Dig set (two different
 * destinations) is mixed, not the first destination.
 */

/// The zone a `Valid<Zone>` count reads: `Count$Valid` counts the battlefield, `Count$ValidExile` exile, and so on.
/// Empty when the suffix names no zone.
inline QString countedZone(const QString &validSuffix)
{
    static const QSet<QString> zones = {"Exile", "Hand", "Graveyard", "Library", "Command", "Stack"};
    if (validSuffix.isEmpty() || validSuffix == QLatin1String("Battlefield")) {
        return QStringLiteral("Battlefield");
    }
    return zones.contains(validSuffix) ? validSuffix : QString();
}

/// True when @p key is set to a real value: `False` (in any case) means the link does not do it.
inline bool plannedKeySet(const ScriptAbility &link, const QString &key)
{
    return link.has(key) && link.param(key).trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) != 0;
}

/// The single zone a move link sends cards to, from `DestinationZone$`, `Destination$` and `DestinationZone2$`:
/// empty when none names one, "?" when they name different zones (a split destination).
inline QString plannedSetDestination(const ScriptAbility &link)
{
    QString one;
    for (const char *key : {"DestinationZone", "Destination", "DestinationZone2"}) {
        const QStringList zones = link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &zone : zones) {
            const QString trimmed = zone.trimmed();
            if (trimmed.isEmpty()) {
                continue;
            }
            if (!one.isEmpty() && one != trimmed) {
                return QStringLiteral("?");
            }
            one = trimmed;
        }
    }
    return one;
}

/// Where a planned set goes after @p zone: "?" when @p zone is unknown (empty or already mixed) or disagrees with
/// @p known. An empty destination never keeps the earlier zone: the cards may be anywhere.
inline QString mergePlannedSetZone(const QString &known, const QString &zone)
{
    if (zone.isEmpty() || zone == QLatin1String("?")) {
        return QStringLiteral("?");
    }
    if (known.isEmpty()) {
        return zone;
    }
    return known == zone ? known : QStringLiteral("?");
}

/// What one planned pass does to the Remembered and Imprinted sets, as far as its links say.
struct PlannedSetWalk
{
    QString remembered;
    QString imprinted;
    bool clearedRemembered = false;
    bool clearedImprinted = false;
};

inline void walkPlannedSetZones(const QList<ScriptAbility> &links,
                                const QMap<QString, QString> &svars,
                                PlannedSetWalk &walk,
                                int depth)
{
    static const QStringList rememberKeys = {
        QStringLiteral("RememberChanged"),    QStringLiteral("RememberMilled"),    QStringLiteral("RememberFound"),
        QStringLiteral("RememberTargets"),    QStringLiteral("RememberLKI"),       QStringLiteral("Remember"),
        QStringLiteral("RememberSacrificed"), QStringLiteral("RememberDiscarded"), QStringLiteral("RememberDestroyed")};
    static constexpr int kMaxNestedLinks = 16;
    for (const ScriptAbility &link : links) {
        if (link.api == QLatin1String("Cleanup")) {
            for (const auto &[key, zone] : {std::pair{QStringLiteral("ClearRemembered"), &walk.remembered},
                                            std::pair{QStringLiteral("ClearImprinted"), &walk.imprinted}}) {
                if (link.param(key).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
                    zone->clear();
                    (zone == &walk.remembered ? walk.clearedRemembered : walk.clearedImprinted) = true;
                }
            }
            continue;
        }
        if (link.api == QLatin1String("RepeatEach") && depth < 3) {
            // A per-player pass runs its own chain once for each player: follow it to see where it puts the sets.
            QList<ScriptAbility> each;
            for (QString key = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
                 !key.isEmpty() && each.size() < kMaxNestedLinks;) {
                const ScriptAbility one = ScriptAbility::parse(svars.value(key));
                if (!one.isValid()) {
                    break;
                }
                each.append(one);
                key = one.param(QStringLiteral("SubAbility")).trimmed();
            }
            walkPlannedSetZones(each, svars, walk, depth + 1);
            continue;
        }
        // ForgetOtherRemembered$ keeps only what this link remembers, so the set starts over before its own merge;
        // ForgetChanged$ drops the cards this link moved, so it starts over after them. Either way the set is the
        // pass's own from there on, as after a Cleanup$ ClearRemembered.
        if (plannedKeySet(link, QStringLiteral("ForgetOtherRemembered"))) {
            walk.remembered.clear();
            walk.clearedRemembered = true;
        }
        const QString to = plannedSetDestination(link);
        if (plannedKeySet(link, QStringLiteral("ImprintCards"))) {
            // imprints the cards earlier links remembered, where those were put
            walk.imprinted = mergePlannedSetZone(walk.imprinted, walk.remembered);
        }
        bool remembers = false;
        for (const QString &key : rememberKeys) {
            remembers = remembers || plannedKeySet(link, key);
        }
        if (remembers) {
            walk.remembered = mergePlannedSetZone(walk.remembered, to);
        }
        if (plannedKeySet(link, QStringLiteral("Imprint")) || plannedKeySet(link, QStringLiteral("ImprintFound"))) {
            walk.imprinted = mergePlannedSetZone(walk.imprinted, to);
        }
        if (plannedKeySet(link, QStringLiteral("ForgetChanged"))) {
            walk.remembered.clear();
            walk.clearedRemembered = true;
        }
    }
}

/// Where the pass leaves its planned Remembered and Imprinted sets, as far as its links (and the chains nested in
/// them) say: the destination of the links that move them (kept through links that only add to them), starting over
/// after a Cleanup clears them. Empty when no link says where they go, "?" when the links disagree.
inline QPair<QString, QString> plannedSetZones(const QList<ScriptAbility> &pass, const QMap<QString, QString> &svars)
{
    PlannedSetWalk walk;
    walkPlannedSetZones(pass, svars, walk, 0);
    // only a set the pass cleared is the pass's own: the cards already there before it are not modelled
    return {walk.clearedRemembered ? walk.remembered : QStringLiteral("?"),
            walk.clearedImprinted ? walk.imprinted : QStringLiteral("?")};
}

} // namespace rules

#endif
