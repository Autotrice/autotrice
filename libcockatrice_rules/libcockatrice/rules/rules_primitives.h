// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RULES_PRIMITIVES_H
#define COCKATRICE_RULES_RULES_PRIMITIVES_H

#include <QChar>
#include <QHash>
#include <QString>
#include <QStringList>
#include <initializer_list>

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

/// wubrgNames() in lower case, for the script words and stored choices that are compared that way.
inline const QStringList &wubrgLowerNames()
{
    static const QStringList names = {QStringLiteral("white"), QStringLiteral("blue"), QStringLiteral("black"),
                                      QStringLiteral("red"), QStringLiteral("green")};
    return names;
}

/// The five mana letters in the same order as wubrgNames().
inline const QString &wubrgLetters()
{
    static const QString letters = QStringLiteral("WUBRG");
    return letters;
}

/// wubrgLetters() in lower case, the colour codes a token and a mana counter are stored under.
inline const QString &wubrgLowerLetters()
{
    static const QString letters = QStringLiteral("wubrg");
    return letters;
}

/// wubrgLetters() followed by `C`, for colorless mana (CR 106.1b).
inline const QString &wubrgColorlessLetters()
{
    static const QString letters = QStringLiteral("WUBRGC");
    return letters;
}

/// wubrgNames() followed by `Colorless` (CR 105.2c).
inline const QStringList &wubrgColorlessNames()
{
    static const QStringList names = wubrgNames() + QStringList{QStringLiteral("Colorless")};
    return names;
}

/// wubrgNames() followed by `Any`, the words an `Adamant$` value may be.
inline const QStringList &wubrgAnyNames()
{
    static const QStringList names = wubrgNames() + QStringList{QStringLiteral("Any")};
    return names;
}

/// The WUBRG place of a colour word or mana letter in any case (`white`, `W`, `w`), or -1.
inline int wubrgIndexCi(QStringView nameOrLetter)
{
    if (nameOrLetter.size() == 1) {
        return static_cast<int>(wubrgLetters().indexOf(nameOrLetter.at(0).toUpper()));
    }
    for (int i = 0; i < wubrgLowerNames().size(); ++i) {
        if (nameOrLetter.compare(wubrgLowerNames().at(i), Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

/// @p text split at @p separator (a character, string or pattern) with each part trimmed. Parts are dropped by
/// @p behavior before they are trimmed, so a part of only spaces stays, as an empty string.
template <typename Separator>
QStringList
splitTrimmed(const QString &text, const Separator &separator, Qt::SplitBehavior behavior = Qt::SkipEmptyParts)
{
    QStringList out;
    for (const QString &part : text.split(separator, behavior)) {
        out.append(part.trimmed());
    }
    return out;
}

/// True for one of the five colour words.
inline bool isWubrgName(const QString &word)
{
    return wubrgNames().contains(word);
}

/// True for one of the five colour words or `Colorless`.
inline bool isWubrgOrColorlessName(const QString &word)
{
    return wubrgColorlessNames().contains(word);
}

/// The colour's place in WUBRG order (0 for White to 4 for Green), or -1.
inline int wubrgIndex(const QString &word)
{
    return static_cast<int>(wubrgNames().indexOf(word));
}

/// The colour's mana letter (`W`, `U`, `B`, `R`, `G`), or a null QChar.
inline QChar wubrgLetter(const QString &word)
{
    const int index = wubrgIndex(word);
    return index < 0 ? QChar() : wubrgLetters().at(index);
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
    const auto index = wubrgLetters().indexOf(letter);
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

/// forgeZoneToServerZone() for a reader that takes only the Forge zones in @p allowed; empty for any other.
inline QString forgeZoneToServerZoneIn(const QString &forgeZone, std::initializer_list<const char *> allowed)
{
    for (const char *zone : allowed) {
        if (forgeZone == QLatin1String(zone)) {
            return forgeZoneToServerZone(forgeZone);
        }
    }
    return {};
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
