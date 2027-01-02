// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COST_H
#define COCKATRICE_RULES_COST_H

#include "card_script.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

/**
 * Parsed Forge costs (docs/forge-rules.md, "Mana and costs"). Parsing only: nothing here
 * pays, taps or touches a pool. Paying is explicit and later, and never blocks resolving.
 */
namespace rules
{

/// One mana symbol of a Forge `ManaCost:` or of a `Cost$` (`2`, `W`, `WU`, `2W`, `WP`, `X`, `S`, `C`).
struct ManaShard
{
    enum Kind
    {
        Generic,   ///< `2`: `generic` mana of any type
        Colored,   ///< `W`: one coloured mana
        Colorless, ///< `C`: one colourless mana specifically
        Snow,      ///< `S`
        X,         ///< `X`
        Hybrid,    ///< `WU`: either colour (also `CW`, colourless/colour)
        TwoBrid,   ///< `2W`: two generic or one coloured
        Phyrexian, ///< `WP`: one coloured or 2 life (`WUP` is hybrid Phyrexian)
    };

    Kind kind = Generic;
    int generic = 0; ///< Generic: the amount. TwoBrid: 2.
    QString colors;  ///< Colored, Hybrid, TwoBrid, Phyrexian: the colour letters in `WUBRGC`, in order
    QString text;    ///< As written
    /// A mana of an `XColor$` X: its colour is fixed, but it is still generic for a cost reduction.
    bool fromRestrictedX = false;

    /// Mana value contribution (X counts 0, twobrid 2, hybrid and Phyrexian 1).
    [[nodiscard]] int manaValue() const;

    /// Parses one shard. False when the text is not a mana symbol.
    static bool parse(const QString &text, ManaShard &out);
};

/// A Forge mana cost: `2 W W`, `X`, `no cost`, empty (zero cost, e.g. a token or land).
struct ManaCost
{
    QList<ManaShard> shards;
    bool noCost = false; ///< `no cost`: the card cannot be cast for a mana cost
    bool valid = true;   ///< false when some token was not a mana symbol (see invalidTokens)
    QStringList invalidTokens;

    /// Parses `ManaCost:` text or the mana part of a cost (space-separated shards).
    static ManaCost parse(const QString &text);

    [[nodiscard]] int manaValue() const;
    [[nodiscard]] int genericAmount() const; ///< sum of Generic shards
    /// Adds @p n generic mana (CR 107.4, 118.7) to the first Generic shard, or as a new leading one. No-op for n <= 0.
    void addGeneric(int n);
    /// Folds every Generic shard into one leading shard ("2 G", not "1 G 1"); none is left when the total is 0.
    void foldGeneric();
    [[nodiscard]] int xCount() const; ///< number of X shards
    [[nodiscard]] int count(ManaShard::Kind kind) const;
    /// How many shards of exactly this colour letter (Colored shards only).
    [[nodiscard]] int coloredCount(QChar color) const;
    /// Count$xColorPaid: how much of X each type (WUBRGC order) paid, from the mana spent on a spell with this printed
    /// cost. Empty when the split is not certain: the spend must equal the printed cost exactly (a tax, kicker,
    /// reduction, alternative cost or colour conversion changes the total or leaves a colour short) and the generic
    /// part must not be able to absorb any of it. The caller must also know that no conversion (CR 609.4b), cost
    /// modifier, convoke or other payment change re-typed or re-priced the spend: totals and per-colour counts cannot
    /// reveal an offsetting tax and reduction, or converted mana paying a printed shard.
    [[nodiscard]] QList<int> xColorSplit(const QList<int> &spent, int xPaid) const;
    [[nodiscard]] bool isEmpty() const
    {
        return shards.isEmpty();
    }
};

/// A non-mana cost part: `Sac<1/CARDNAME>`, `PayLife<2>`, `SubCounter<1/LOYALTY>`, `tapXType<2/Creature/creatures>`.
struct CostPart
{
    QString kind;   ///< `Sac`, `PayLife`, `Discard`, ...; the whole token when it has no `<>` (`Mandatory`)
    int amount = 0; ///< first argument when an integer
    bool amountIsX = false;
    QString amountText;  ///< first argument as written (`1`, `X`, ``)
    QString selector;    ///< second argument (`CARDNAME`, `Creature.Other`, `LOYALTY`)
    QString description; ///< third argument, human readable
    QString raw;         ///< the whole token

    /// `AddCounter<N/LOYALTY>` is +N, `SubCounter<N/LOYALTY>` is -N (N a plain integer); anything else
    /// (an X amount, another counter) is not a loyalty cost.
    [[nodiscard]] std::optional<int> loyaltyDelta() const;
    /// `SubCounter<X/LOYALTY>`, the player announces X and pays that many loyalty counters.
    [[nodiscard]] bool isLoyaltyX() const;
    /// `SubCounter<All/TYPE>` on the source (a counter type other than loyalty): the activation removes every counter
    /// of the type, and `SVar$CostCountersRemoved` reads how many.
    [[nodiscard]] bool isCountersAll() const;
    /// `SubCounter<N/TYPE>`: N (a number, at least 1) counters of one type, not loyalty, off the ability's source.
    [[nodiscard]] bool isOwnCounters() const;
    /// `RollDice<1/SIDES/NAME>`: roll one die as a cost; the result is the ability's SVar NAME (Clay Golem's X).
    /// SIDES is 2..1000 and NAME a plain SVar name; anything else is not a roll cost the server can pay.
    [[nodiscard]] bool isRollDice() const;
    [[nodiscard]] int rollSides() const;

    /// The part names its own source (`CARDNAME`, or `NICKNAME` for a short name: CR 201.5c), not a card to pick.
    [[nodiscard]] bool targetsSelf() const;
};

/// Whether @p name is how a script refers to the ability's own source in a cost selector (`CARDNAME`, `NICKNAME`).
[[nodiscard]] bool isSourceName(const QString &name);

/// What a cost part asks for, independent of any one caller. Each caller keeps only its own acceptance policy (which
/// of these kinds its context can pay) and reads the parameters from here.
enum class CostPartKind
{
    Other,        ///< not a kind the callers share (`Draw`, `Forage`, `Blight`, ...): read `CostPart::kind`
    PayLife,      ///< `PayLife<N>`
    PayEnergy,    ///< `PayEnergy<N>`
    GainLife,     ///< `GainLife<N/Player.Opponent>`: another player gains the life
    Sacrifice,    ///< `Sac<N/Valid>`
    Discard,      ///< `Discard<N/Valid>`; `wholeHand` and `random` name the forms that pick nothing
    ReturnToHand, ///< `Return<N/Valid>`: a battlefield permanent goes to hand
    Exile,        ///< `Exile<N/Valid>`: a battlefield permanent goes to exile
    ExileFromGrave,
    ExileFromHand,
    TapType,    ///< `tapXType<N/Valid>`
    UntapType,  ///< `untapYType<N/Valid>`
    Reveal,     ///< `Reveal<N/Valid>`: matching hand cards are shown, and stay
    RevealHand, ///< `Reveal<N/Hand>`: the whole hand is shown; no pick, and not paid yet (CR 701.20a)
    Behold,     ///< `Behold<N/Valid>`
    Unattach,   ///< `Unattach<Valid/text>`: takes something off the ability's own permanent
    AddCounter,
    SubCounter,
    Mill,
    Exert,
};

/// Whether a cost part of @p kind is one the server asks the payer to pick a card, permanent or player for (what
/// `costPickParts` counts). Support checks and the payment share this list.
[[nodiscard]] bool isPickCostKind(CostPartKind kind);

/// One cost part, classified. The parameters are the ones every caller needs; anything else is in `part`.
struct ClassifiedCostPart
{
    CostPartKind kind = CostPartKind::Other;
    bool amountLiteral = false; ///< the first argument is an integer (read in `amount`)
    int amount = 0;
    bool amountIsX = false;
    QString selector;            ///< the type or zone argument, trimmed (for `Unattach`, its first argument)
    bool refersToSource = false; ///< the selector is `CARDNAME` or `NICKNAME`
    bool wholeHand = false;      ///< the selector is `Hand`
    bool random = false;         ///< the selector is `Random`
    bool originalHost = false;   ///< `Unattach<OriginalHost...>`: the granting card comes off
};

/// The one place a cost part's kind string is turned into a meaning (CR 118, 601.2f).
[[nodiscard]] ClassifiedCostPart classifyCostPart(const CostPart &part);

/// An ability cost or spell cost: a mana part, `T`/`Q`, and `Name<args>` parts.
struct Cost
{
    ManaCost mana;
    bool tap = false;   ///< `T`
    bool untap = false; ///< `Q`
    QList<CostPart> parts;
    /// Tokens that were neither mana, `T`, `Q` nor `Name<...>` (`Mandatory`, `XMin1`, `Y:This ability ...`
    /// noise). They are also in parts, so nothing is dropped.
    QStringList unknownTokens;
    /// `XMin<N>`: the announced X must be at least N (Forge: "X can't be zero" is `XMin1`). 0 when the cost has none.
    int xMin = 0;
    bool empty = true; ///< no cost text at all (a `Cost$ 0`-less free ability)
    /// SetCost RaiseTo: the mana actually paid is at least this, whichever hybrid/Phyrexian reading the payer picks
    /// (CR 601.2f: that choice comes before the floor applies). 0 when no such floor.
    int minimumMana = 0;
    /// Generic mana already paid (Delve, Improvise) that `mana` has no generic shard for: only a reading that owes this
    /// much generic mana, such as `{2/B}` paid with two or `{R/P}` paid with life under a minimum, can be picked.
    int genericPaid = 0;
    /// `XColor$`: the only colours the mana of each `X` may be (one or two of `WUBRG`); empty = any mana. The payer
    /// sets it before withX().
    QString xColors;

    /// Parses a `Cost$` value.
    static Cost parse(const QString &text);
    /// For a payer that enforces xMin (the announced X must reach it): the `XMin<N>` token is read, so it is no longer
    /// an unknown part. A cost with no X to bound keeps it unknown.
    [[nodiscard]] Cost withXMinRead() const;

    /// The cost of casting `ability` (an `SP$` line): its `Cost$` when it has one, else the face's `ManaCost:`.
    static Cost forSpell(const CardFace &face, const ScriptAbility &ability);

    [[nodiscard]] const CostPart *part(const QString &kind) const;
    /// The net loyalty change this cost makes (one loyalty part), or nothing when it has none.
    [[nodiscard]] std::optional<int> loyaltyDelta() const;
    /// Whether a part adds or removes the source's own loyalty counters (a loyalty symbol in the cost, CR 606.1).
    [[nodiscard]] bool hasLoyaltyCost() const;
    /// The one loyalty part is `SubCounter<X/LOYALTY>` and there is no other loyalty part.
    [[nodiscard]] bool hasLoyaltyX() const;
    /// This cost without what the activation of a granted ability pays on its source itself: `Q`, and
    /// the one `SubCounter<N/TYPE>` part (two such parts are left in, and stay unsupported).
    [[nodiscard]] Cost withoutGrantPaid() const;
    /// True when the cost has a `Q` or own-counter part: only a granted ability activated on the battlefield pays it.
    [[nodiscard]] bool hasGrantPaidPart() const;
    /// How many `PayLife<X>` parts the cost has (the announced X is paid as life).
    [[nodiscard]] int lifeXCount() const;
    /// This cost with every `X` in it fixed to @p x (X >= 0): each `X` mana shard as @p x generic mana (with xColors,
    /// as @p x shards of that colour, or two-colour hybrid ones), each
    /// `PayLife<X>` as @p x life, and each `Sac<X/...>`, `Discard<X/...>`, `Exile...<X/...>`, `SubCounter<X/TYPE>`,
    /// `tapXType<X/...>` and other `<X/...>` cost part as that many cards, counters or permanents. The same cost when
    /// it has none.
    [[nodiscard]] Cost withX(int x) const;
    /// This cost with @p extra added @p times over (an additional cost such as Kicker or Buyback): mana shards and
    /// parts are appended, so what the server can't pay in @p extra shows in unsupportedReasons().
    [[nodiscard]] Cost plus(const Cost &extra, int times = 1) const;

    /// Why the server cannot pay this by itself yet (v1: generic, WUBRG, C, two-colour hybrid, twobrid,
    /// Phyrexian, snow, `T`, `PayLife<int>`): `cost:X`, `cost:Sac`, `cost:Q`,
    /// `cost:unknown`, ... Empty when v1 can pay it. Never needed to resolve a card.
    /// @p allowRollDice: the caller is paying an activated ability's cost itself, so a `RollDice<1/SIDES/NAME>` part
    /// is payable (alt, mana-ability, unless and mode costs leave it `cost:RollDice`).
    /// @p allowX: the caller reads an `X` mana shard itself (a trigger's own unless cost).
    [[nodiscard]] QStringList unsupportedReasons(bool allowRollDice = false, bool allowX = false) const;
    [[nodiscard]] bool isSupported() const
    {
        return unsupportedReasons().isEmpty();
    }
};

/// The colour letters (in `WUBRG` order) an `XColor$` value names: `Black`, `R`, `Black,Red`. Empty when the value is
/// not one or two colours, so the server can't hold the X to it.
[[nodiscard]] QString xColorLetters(const QString &value);

/// Whether @p line is a loyalty ability: `Planeswalker$ True`, or the source's loyalty counters in its `Cost$`. It is
/// counted as one and is never a mana ability (CR 605.1a).
[[nodiscard]] bool isLoyaltyAbility(const ScriptAbility &line);

/// Whether @p line is the ability CardScript::parse expands `K:Ninjutsu:<cost>` into (`Activated.Ninjutsu`).
[[nodiscard]] bool isNinjutsuAbility(const ScriptAbility &line);

} // namespace rules

#endif
