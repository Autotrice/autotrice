// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RESTRICTED_MANA_H
#define COCKATRICE_RULES_RESTRICTED_MANA_H

#include "cost_payment.h"
#include "mana_provenance.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

/**
 * Restricted mana (`RestrictValid$` on a Mana effect): the parsed restriction, and a pure ledger of floating lots.
 * Pure (no server types). allows() answers No only when sure: anything unreadable, unknown or doubtful is Unknown,
 * because a later slice blocks a payment on No.
 */
namespace rules
{

/// `Mode$ ManaRestriction | ValidSource$ <sel> [| InvertValidSource$ True] | EffectZone$ All`: a spell's own rule on
/// what produced the mana that pays for it ("Spend only mana produced by basic lands to cast this spell"; Hogaak's
/// inverted `Card,Emblem` allows no source at all). Read from the spell's own statics when the cast is priced.
struct SpendSourceRule
{
    bool present = false;
    bool invert = false;
    ValidSelector source;
    QStringList reasons; ///< why the line can't be run (empty: it can)

    /// An unreadable selector or a zone other than `All` leaves `reasons` filled.
    static SpendSourceRule parse(const QString &validSource, bool invert, const QString &effectZone);
    /// Whether mana from @p sourceFacts may pay for the spell: Yes / No, Unknown when the selector can't tell.
    [[nodiscard]] Match allows(const CardFacts &sourceFacts) const;
};

/// What a payment is for.
struct SpendPurpose
{
    enum Kind
    {
        Spell,
        Ability,
        TurnFaceUp,
        Foretell,
        Plot,  ///< plotting a card (CR 702.170a): a special action
        Other, ///< not said: every restriction answers Unknown
    };
    Kind kind = Other;
    CardFacts facts;            ///< the spell, or the ability's source
    bool onBattlefield = false; ///< Ability: the source is a permanent
    /// Set by a caller that found this spell among the cards the hosting Effect remembers: a ManaConvert line about
    /// `IsRemembered` / `Spell.MayPlaySource` covers it only then.
    bool rememberedChecked = false;
    /// F4-S7 TurnFaceUp: which keyword the face-down card is turned up with ("Morph" or "Disguise"; empty = not said).
    /// `Static.MorphUp` is Yes only for Morph. Never the card's name or any other part of its hidden face.
    QString turnUpKeyword;
    /// MANA-FACTS: the cost being paid (before X is chosen). Each Known flag is false where the server can't say, which
    /// makes `CostContainsX` / `CostContainsC` Unknown. Having an X cost is about the cost, not the value: X = 0
    /// counts.
    bool costKnown = false;
    bool costHasX = false;
    bool costColorlessKnown = false;
    bool costHasColorless = false; ///< a {C} symbol in the cost
    /// A Spell's own `ManaRestriction` statics (SpendSourceRule): auto-payment taps only sources every rule allows.
    QList<SpendSourceRule> sourceRules;
    /// An activated ability's own `ManaRestriction$ ChosenColor` ("spend only mana of the chosen color"): when
    /// `limitMana` is set, only mana whose letter is in `onlyMana` may pay (empty = no colour is readable: none may).
    bool limitMana = false;
    QString onlyMana;
};

/// One parsed `RestrictValid$`: comma-separated terms, `Spell[.props]` or `Activated[.props]`.
class ManaRestriction
{
public:
    static ManaRestriction parse(const QString &text);

    /// False when at least one term was not understood (allows() then never answers a sure No on its own).
    [[nodiscard]] bool isReadable() const
    {
        return readable;
    }
    /// Terms are ORed: any Yes is Yes; else any Unknown or unreadable term is Unknown; else No.
    /// The lot's chosen type and colour are read from purpose.facts.sourceChosen*.
    [[nodiscard]] Match allows(const SpendPurpose &purpose) const;
    /// "creature spells", "spells with mana value 4 or more"; the raw text in quotes for anything else.
    [[nodiscard]] QString describe() const;
    [[nodiscard]] const QString &text() const
    {
        return raw;
    }

    struct Prop
    {
        enum Kind
        {
            Battlefield,
            ExtraType, ///< a type word ValidSelector lacks
            Selector,
            ChosenType,
            ChosenColor,
            Fact, ///< MANA-FACTS: one of the spell facts below, read from SpendPurpose
        };
        enum FactId
        {
            Kicked,
            HasXCost,
            Colorless,
            CastFromGraveyard,
            CastFromExile,
            CastFromHand,
            Flashback,
            ThreeColors,
            Devoid,
        };
        FactId fact = Kicked;
        Kind kind = Selector;
        QString name;
        bool negated = false;
        ValidSelector selector; ///< Selector: `Card.<name>`
    };
    /// A whole term that is one word: `CostContainsX` and kin.
    enum Bare
    {
        NoBare,
        CostContainsX,
        CostContainsC,
        CantCastSpellFromHand,
        CantCastNonArtifactSpells,
        NonSpell,
    };
    /// F4-S7: `Static.<word>` terms: a special action (CR 116) the mana may pay for.
    enum StaticKind
    {
        NoStatic,
        IsTurnFaceUp, ///< turning a permanent face up (CR 116.2b)
        MorphUp,      ///< turning a morph face up (CR 702.37)
        Foretelling,  ///< foretelling a card (CR 702.143a)
    };
    struct Term
    {
        Bare bare = NoBare;
        StaticKind staticKind = NoStatic;
        bool isSpell = false;
        bool readable = false;
        QList<Prop> props;
        QString raw;
    };

private:
    QString raw;
    bool readable = false;
    QList<Term> terms;
};

/// Mana of one type that may be spent only as its restriction allows.
struct ManaLot
{
    int type = 0; ///< index in ManaPool (WUBRGC)
    int count = 0;
    ManaRestriction restriction;
    QString sourceName;
    QString chosenType, chosenColor; ///< the source's choices when the mana was made
    [[nodiscard]] bool sameKind(const ManaLot &other) const;
};

/// One player's lots. Invariant: per type, lots total no more than the counter; counter minus lots is free mana.
class RestrictedMana
{
public:
    void add(const ManaLot &lot); ///< merges with an identical lot
    /// Drops lots of @p type beyond @p counterValue: the newest first (free mana goes first by being the remainder).
    void clamp(int type, int counterValue);
    /// Free mana plus lots answering Yes (plus Unknown lots when @p includeUnknown).
    [[nodiscard]] ManaPool usable(const ManaPool &counters, const SpendPurpose &purpose, bool includeUnknown) const;
    /// Spends @p spend: per type matching lots (oldest first), then free mana, then Unknown lots, then non-matching
    /// ones. Returns the lots taken (to put back on undo). @p counters is the pool before the spend.
    QList<ManaLot> take(const ManaPool &spend, const ManaPool &counters, const SpendPurpose &purpose);
    /// Undo of a tap: removes these lots. False, and nothing changes, when one is not there in full.
    bool remove(const QList<ManaLot> &lots);
    void clear();
    [[nodiscard]] const QList<ManaLot> &lots() const
    {
        return held;
    }
    [[nodiscard]] int total(int type) const;

    /// CS8 provenance (kept in step with the lots: clamp() and clear() cover it too).
    void addProvenance(const ProvenanceLot &lot); ///< merges with an identical lot
    /// Undo of a tap or a spend: removes these lots as far as they are there (the counters win; never refuses).
    void removeProvenance(const QList<ProvenanceLot> &lots);
    /// Spends @p spend: first the mana tapped for this payment (@p tapped, counted exactly), then unknown-origin mana,
    /// then the oldest lots. Fills @p out and returns the lots taken (to put back on undo). @p counters is the pool
    /// before the spend, with the tapped mana in it. With @p allowed set (a spell's ManaRestriction), only lots it
    /// accepts are spent, and no unknown-origin mana.
    QList<ProvenanceLot> takeProvenance(const ManaPool &spend,
                                        const ManaPool &counters,
                                        const QList<ProvenanceLot> &tapped,
                                        SpentProvenance &out,
                                        const std::function<bool(const ProvenanceLot &)> &allowed = {});
    [[nodiscard]] const QList<ProvenanceLot> &provenance() const
    {
        return origins;
    }

    static Match lotAllows(const ManaLot &lot, const SpendPurpose &purpose);

private:
    QList<ManaLot> held;
    QList<ProvenanceLot> origins;
};

} // namespace rules

#endif
