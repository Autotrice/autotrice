// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMMANDER_PARTY_H
#define COCKATRICE_RULES_COMMANDER_PARTY_H

#include <QList>
#include <QString>
#include <QStringList>

/**
 * Commander Party: the WPN event series that adds an extra layer of rules to a
 * Commander game (party cards, a shared play aid and its tracked state).
 *
 * This file is data only: the catalog of past rulesets and what each one puts on
 * the table. The web client renders it and the server tracks it; neither keeps
 * its own copy. A piece of a ruleset whose exact wording is not public carries a
 * summary and `documented == false`, so the UI can say so instead of inventing
 * rules.
 */
namespace rules::party
{

/// One party (faction) card a player picks at the start of a Commander Party game.
struct PartyCardDef
{
    QString id;             ///< stable slug, unique within the ruleset ("bloomburrow-bird")
    QString name;           ///< the name shown on the card ("Bird")
    QString subtitle;       ///< what it represents ("Animalfolk")
    QString text;           ///< its rules text, as documented
    QString scriptKey;      ///< token-script key for automation; empty when the card is played by hand
    QString script;         ///< Forge-style script text for @ref scriptKey (SVar lines), empty when none
    bool documented = true; ///< false when @ref text is a summary, not the card's own wording
};

/// One space of the shared play aid (a season, a room, a locale, a map spot...).
struct PartySpaceDef
{
    QString id;
    QString name;
    QString text;
    QString scriptKey;
    QString script;
    bool documented = true;
};

/// A value the table tracks together or per player (bounty counters, unlocked rooms...).
struct PartyCounterDef
{
    QString key;   ///< stable key, unique within the ruleset
    QString label; ///< what the players see
    int initial = 0;
    int min = 0;
    int max = 999;
    bool perPlayer = false; ///< each player has their own value (otherwise the table shares one)
    /// For a shared counter: the per-player counter key its value can be taken into ("rob the vault").
    QString movesTo;
};

/// A state a player can be in (Upstanding Citizen / On the Run...).
struct PartyStatusDef
{
    QString id;
    QString label;
    QString text;
};

/// One past Commander Party event, fully described.
struct PartyRulesetDef
{
    QString id;            ///< stable slug, unique in the catalog ("bloomburrow")
    QString name;          ///< "Commander Party: Bloomburrow"
    QString setCode;       ///< "BLB"
    QString summary;       ///< a sentence or two about the event
    QString boardName;     ///< "Season Wheel"; empty when the event has no board
    QString positionLabel; ///< what the position is ("Season")
    QString setup;         ///< how the board is set up ("Place the Season Token on ...")
    int startIndex = 0;
    bool ring = true; ///< the board wraps around (a wheel) rather than ending at its last space (a track)
    bool positionPerPlayer =
        false;                   ///< each player has their own marker on the board (a race) instead of one shared token
    bool positionEnabled = true; ///< the board has a marker at all (some boards are only a set of places with counters)
    QList<PartySpaceDef> spaces;
    QList<PartyCardDef> cards;
    QList<PartyCounterDef> counters;
    QList<PartyStatusDef> statuses;
};

/// The whole catalog, in release order. Built once.
[[nodiscard]] const QList<PartyRulesetDef> &rulesets();

/// The ruleset with @p id, or nullptr.
[[nodiscard]] const PartyRulesetDef *findRuleset(const QString &id);

/// The ids of every ruleset in the catalog, in order.
[[nodiscard]] QStringList rulesetIds();

} // namespace rules::party

#endif
