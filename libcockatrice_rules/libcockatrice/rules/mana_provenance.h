// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MANA_PROVENANCE_H
#define COCKATRICE_RULES_MANA_PROVENANCE_H

#include "valid_selector.h"

#include <QList>

/**
 * CS8: where floating and spent mana came from (Treasure, creature, ...). Pure types with no dependencies beyond
 * ValidSelector's Match, so SpellFacts can carry them. The ledger itself is RestrictedMana (restricted_mana.h).
 */
namespace rules
{

/// CS8: what kind of permanent a tap came from (bit mask in ProvenanceLot::facts).
struct ManaOrigin
{
    enum Fact
    {
        Treasure = 1,
        Artifact = 2,
        Creature = 4,
        Snow = 8,
        Cave = 16,
        Desert = 32,
    };
    static constexpr int FactCount = 6;
    static constexpr int SnowIndex = 3; ///< bit position of Snow, the one fact read per mana type
    static int bitOf(int index)
    {
        return 1 << index;
    }
};

/// CS8: mana of one type floating in the pool and where it came from (the tapped permanent: its facts when tapped,
/// and its id + zoneChanges). Every tap adds one, restricted or not, beside the restricted lots.
struct ProvenanceLot
{
    int type = 0; ///< index in ManaPool (WUBRGC)
    int count = 0;
    int facts = 0; ///< ManaOrigin bits
    int sourceId = -1;
    int sourceZoneChanges = 0;
    /// MANA-ADDKEYWORDS: keywords this mana carries to the spell it pays for, the `AddsKeywordsValid$` selector as
    /// written (empty: every spell) and whether they stay (no `AddsKeywordsUntil$`). Empty for ordinary mana.
    QStringList keywords;
    QString keywordValid;
    bool keywordPermanent = false;
    /// MANA-SPENT-TRIGGER: the SVar of the source's `TriggersWhenSpent$` this mana carries (CR 106.6); empty otherwise.
    QString spentSvar;
    [[nodiscard]] bool sameKind(const ProvenanceLot &other) const
    {
        return type == other.type && facts == other.facts && sourceId == other.sourceId &&
               sourceZoneChanges == other.sourceZoneChanges && keywords == other.keywords &&
               keywordValid == other.keywordValid && keywordPermanent == other.keywordPermanent &&
               spentSvar == other.spentSvar;
    }
};

/// CS8: the mana spent on one spell, as a count range per fact. Mana tapped during the payment is counted exactly; mana
/// that was already floating counts as low (all other mana went first) to high (all mana of the fact went first).
/// Mana of an unknown origin (not tapped) may have any fact, so it only widens high.
struct SpentProvenance
{
    struct Source
    {
        int id = -1;
        int zoneChanges = 0;
        int low = 0;
        int high = 0;
        QString spentSvar; ///< MANA-SPENT-TRIGGER: the source's `TriggersWhenSpent$` SVar, empty for none
        bool operator==(const Source &) const = default;
    };
    bool known = false;
    int low[ManaOrigin::FactCount] = {0, 0, 0, 0, 0, 0};
    int high[ManaOrigin::FactCount] = {0, 0, 0, 0, 0, 0};
    /// Snow mana spent per type (index in ManaPool, WUBRGC), as a low/high range like the fact counts: a spell's
    /// colour-specific "was {S} of this colour spent" (`SnowSpentForCardsColor$`) needs the colour of the snow mana,
    /// which the fact totals above lose.
    int snowLow[6] = {0, 0, 0, 0, 0, 0};
    int snowHigh[6] = {0, 0, 0, 0, 0, 0};
    QList<Source> sources; ///< per tapped permanent
    int unknownHigh = 0;   ///< most unknown-origin mana that may be in the spend
    /// Phyrexian mana symbols the payment paid with 2 life each (Compleated lowers starting loyalty by 2 for each).
    int phyrexianLife = 0;
    /// Is at least @p atLeast mana of @p fact (ManaOrigin::Fact) spent: Yes at both ends, No at neither, else Unknown.
    [[nodiscard]] Match atLeastFrom(int fact, int atLeast) const;
    /// Is at least @p atLeast snow mana of @p type (a ManaPool index, WUBRGC) spent: Yes, No or Unknown as above.
    [[nodiscard]] Match atLeastSnowOf(int type, int atLeast) const;
    /// The same for the mana of permanent (@p id, @p zoneChanges).
    [[nodiscard]] Match atLeastFromSource(int id, int zoneChanges, int atLeast) const;
    bool operator==(const SpentProvenance &) const = default;
};

} // namespace rules

#endif
