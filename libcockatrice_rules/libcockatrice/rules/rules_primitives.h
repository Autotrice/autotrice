// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RULES_PRIMITIVES_H
#define COCKATRICE_RULES_RULES_PRIMITIVES_H

#include <QChar>
#include <QHash>
#include <QString>
#include <QStringList>

/**
 * Small tables that many readers of Forge scripts share: the five colours and the zone names. Each was spelled
 * inline in a dozen places (#4656); keep one copy here. Every lookup is exact and case-sensitive, as Forge writes
 * these words in scripts (`White`, `Battlefield`).
 */
namespace rules
{

/// The five colours in WUBRG order (CR 105.1), as Forge spells them.
inline const QStringList &wubrgNames()
{
    static const QStringList names = {QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black"),
                                      QStringLiteral("Red"), QStringLiteral("Green")};
    return names;
}

/// wubrgNames() followed by `Colorless` (CR 105.2c).
inline const QStringList &wubrgAndColorlessNames()
{
    static const QStringList names = wubrgNames() + QStringList{QStringLiteral("Colorless")};
    return names;
}

/// True for one of the five colour words.
inline bool isWubrgName(const QString &word)
{
    return wubrgNames().contains(word);
}

/// True for one of the five colour words or `Colorless`.
inline bool isWubrgOrColorlessName(const QString &word)
{
    return wubrgAndColorlessNames().contains(word);
}

/// The colour's place in WUBRG order (0 for White to 4 for Green), or -1.
inline int wubrgIndex(const QString &word)
{
    return static_cast<int>(wubrgNames().indexOf(word));
}

/// The colour's mana letter (`W`, `U`, `B`, `R`, `G`), or a null QChar.
inline QChar wubrgLetter(const QString &word)
{
    static const QString letters = QStringLiteral("WUBRG");
    const int index = wubrgIndex(word);
    return index < 0 ? QChar() : letters.at(index);
}

/// wubrgLetter() as a one-letter string, or an empty string.
inline QString wubrgLetterText(const QString &word)
{
    const QChar letter = wubrgLetter(word);
    return letter.isNull() ? QString() : QString(letter);
}

/// The colour word for an upper-case mana letter (`W` to `White`), or an empty string.
inline QString wubrgNameForLetter(QChar letter)
{
    static const QString letters = QStringLiteral("WUBRG");
    const auto index = letters.indexOf(letter);
    return index < 0 ? QString() : wubrgNames().at(index);
}

/// A Forge zone name as the server's zone name (`Battlefield` to `table`), or an empty string for any other word.
/// Covers the seven zones a card can be in during play; `ZoneMoveSpec::serverZoneName` also knows the sideboard and
/// the ante zone, and trims its input.
inline QString forgeZoneToServerZone(const QString &forgeZone)
{
    static const QHash<QString, QString> zones = {{QStringLiteral("Battlefield"), QStringLiteral("table")},
                                                  {QStringLiteral("Graveyard"), QStringLiteral("grave")},
                                                  {QStringLiteral("Hand"), QStringLiteral("hand")},
                                                  {QStringLiteral("Library"), QStringLiteral("deck")},
                                                  {QStringLiteral("Exile"), QStringLiteral("rfg")},
                                                  {QStringLiteral("Stack"), QStringLiteral("stack")},
                                                  {QStringLiteral("Command"), QStringLiteral("command")}};
    return zones.value(forgeZone);
}

/// The SVar name a keyword expansion or grant writes. The prefix keeps it apart from the card script's own `SVar:`
/// lines, which Forge is free to name anything (`ScavengeX`).
inline QString keywordSVar(QStringView name)
{
    return QLatin1String("__kw_") + name;
}

/// True for a name keywordSVar() made.
inline bool isKeywordSVar(QStringView name)
{
    return name.startsWith(QLatin1String("__kw_"));
}

} // namespace rules

#endif
