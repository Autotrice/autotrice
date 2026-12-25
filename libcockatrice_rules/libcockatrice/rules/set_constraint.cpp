// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "set_constraint.h"

#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

QString differentValues(const QList<CardFacts> &chosen, bool power)
{
    QSet<int> seen;
    for (const CardFacts &card : chosen) {
        if (power ? !card.powerKnown : !card.cmcKnown) {
            return power ? QStringLiteral("a chosen card's power can't be read")
                         : QStringLiteral("a chosen card's mana value can't be read");
        }
        const int value = power ? card.power : card.cmc;
        if (seen.contains(value)) {
            return power ? QStringLiteral("the chosen cards must all have different powers")
                         : QStringLiteral("the chosen cards must all have different mana values");
        }
        seen.insert(value);
    }
    return {};
}

QString sharedLandType(const QList<CardFacts> &chosen)
{
    static const QStringList landTypes = {"Cave",  "Desert", "Forest",   "Gate",   "Island",      "Lair",
                                          "Locus", "Mine",   "Mountain", "Plains", "Power-Plant", "Sphere",
                                          "Swamp", "Tower",  "Town",     "Urza's"};
    if (chosen.size() < 2) {
        return {};
    }
    QStringList shared = landTypes;
    for (const CardFacts &card : chosen) {
        if (!card.typesKnown || card.typesMutable) {
            return QStringLiteral("a chosen card's land types can't be read");
        }
        shared.removeIf([&card](const QString &type) { return !card.types.contains(type); });
    }
    return shared.isEmpty() ? QStringLiteral("the chosen cards must share a land type") : QString();
}

} // namespace

QString SetConstraint::violation(const QList<CardFacts> &chosen) const
{
    if (differentPowers) {
        if (const QString reason = differentValues(chosen, true); !reason.isEmpty()) {
            return reason;
        }
    }
    if (differentCmcs) {
        if (const QString reason = differentValues(chosen, false); !reason.isEmpty()) {
            return reason;
        }
    }
    if (shareLandType) {
        if (const QString reason = sharedLandType(chosen); !reason.isEmpty()) {
            return reason;
        }
    }
    if (onePerColorPair) {
        QSet<QString> pairs;
        for (const CardFacts &card : chosen) {
            if (!card.colorsKnown || card.colors.size() != 2) {
                return QStringLiteral("each chosen card must be exactly two colors");
            }
            QStringList colors = card.colors;
            colors.sort();
            const QString pair = colors.join(QLatin1Char('/'));
            if (pairs.contains(pair)) {
                return QStringLiteral("only one card of each color pair can be chosen");
            }
            pairs.insert(pair);
        }
    }
    if (maxTotalPower && !chosen.isEmpty()) {
        int total = 0;
        for (const CardFacts &card : chosen) {
            if (!card.powerKnown) {
                return QStringLiteral("a chosen card's power can't be read");
            }
            total += card.power;
        }
        if (total > *maxTotalPower) {
            return QStringLiteral("the chosen cards total power %1, more than %2").arg(total).arg(*maxTotalPower);
        }
    }
    if (minTotalCardTypes > 0 && !chosen.isEmpty()) {
        static const QSet<QString> cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                                "Kindred",  "Land",   "Planeswalker", "Sorcery"};
        QSet<QString> seen;
        for (const CardFacts &card : chosen) {
            if (!card.typesKnown) {
                return QStringLiteral("a chosen card's types can't be read");
            }
            for (const QString &type : card.types) {
                // CR 205.2a: Tribal is the old name of Kindred, the same card type.
                const QString canonical = type == QLatin1String("Tribal") ? QStringLiteral("Kindred") : type;
                if (cardTypes.contains(canonical)) {
                    seen.insert(canonical);
                }
            }
        }
        if (seen.size() < minTotalCardTypes) {
            return QStringLiteral("the chosen cards have fewer than %1 card types").arg(minTotalCardTypes);
        }
    }
    if (namesFrom) {
        QStringList left = *namesFrom;
        for (const CardFacts &card : chosen) {
            if (!card.nameKnown || !left.removeOne(card.name)) {
                return QStringLiteral("each chosen card must share its name with one of those permanents, "
                                      "one card for each");
            }
        }
    }
    return {};
}

} // namespace rules
