// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COST_PAYMENT_H
#define COCKATRICE_RULES_COST_PAYMENT_H

#include "cost.h"
#include "cost_modifier.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

/**
 * Payment planning for a parsed cost (plan-mana-costs.md decisions 4 and 9; plan-wave4-batch.md, MANA-S3a).
 * Pure: the pool is passed in (the server reads it from the six stock counters), nothing is stored and
 * nothing is paid here. The server half (`CostPayer`, `Command_PayCost`) deducts and records `payment`.
 */
namespace rules
{

/// Mana in a player's pool, or mana spent from it: one count per type, in `WUBRGC` order.
struct ManaPool
{
    int w = 0;
    int u = 0;
    int b = 0;
    int r = 0;
    int g = 0;
    int c = 0;

    static constexpr int TypeCount = 6;
    /// The type letters in index order: `WUBRGC`.
    static QChar letter(int index);
    /// Index of a type letter in `WUBRGC`, or -1.
    static int indexOf(QChar letter);

    [[nodiscard]] int total() const
    {
        return w + u + b + r + g + c;
    }
    [[nodiscard]] int at(int index) const;
    int &at(int index);
    [[nodiscard]] bool isEmpty() const
    {
        return total() == 0;
    }
    /// `2W 1C` style, types with nothing left out; `0` when empty.
    [[nodiscard]] QString toString() const;

    bool operator==(const ManaPool &other) const;
    bool operator!=(const ManaPool &other) const
    {
        return !(*this == other);
    }
};

/// MANA-CONVERT: "you may spend mana as though it were mana of any color" (CR 609.4b). Which costs each type of mana
/// may pay. Only how the mana may be spent changes: the pool, restrictions and the colours recorded as spent stay real.
struct ManaConversion
{
    /// also[i] has bit j set when mana of type i may pay a cost of type j (both `WUBRGC`), besides its own type.
    int also[ManaPool::TypeCount] = {};
    /// A `<-` word ("only as though it were X", Celestial Dawn): only[i] has bit j set when mana of type i may pay
    /// type j and nothing else (generic mana is always payable). 0: type i keeps its own type and `also`.
    int only[ManaPool::TypeCount] = {};
    /// Part of the pool that keeps its own type and is spent first: creatures tapped for convoke are not mana.
    ManaPool literal;

    void allow(int from, int to)
    {
        also[from] |= 1 << to;
    }
    /// Takes ways to spend away: @p from may then be spent only as the types in @p types (a bit per type).
    void restrictTo(int from, int types)
    {
        const int merged = only[from] == 0 ? types : (only[from] & types);
        // An empty mask would read as "no restriction": keep a bit no mana type has.
        only[from] = merged == 0 ? (1 << ManaPool::TypeCount) : merged;
    }
    /// Any colour: every type pays W, U, B, R and G. Coloured mana still does not pay {C}.
    void allowAnyColor();
    /// Any type: every type also pays {C}.
    void allowAnyType();
    void merge(const ManaConversion &other); ///< all the ways either one allows, and both restrictions
    [[nodiscard]] bool isIdentity() const;
    /// The types mana of type @p from may pay: its own and `also`, or only what a `<-` word left.
    [[nodiscard]] int payableTypes(int from) const
    {
        return only[from] != 0 ? only[from] : (also[from] | (1 << from));
    }
    [[nodiscard]] bool pays(int from, int to) const
    {
        return (payableTypes(from) & (1 << to)) != 0;
    }
    /// `ManaConversion$`: space-separated `<AnyType|White|..|C>-><AnyColor|AnyType|White|..>` words; nothing when a
    /// word is anything else.
    static std::optional<ManaConversion> parse(const QString &text);
};

/// What a payment takes: mana from the pool and life.
struct PaymentChoice
{
    ManaPool spend;
    int life = 0;
};

/// What paying a cost from a pool takes, or why it can't be paid automatically.
struct PaymentPlan
{
    enum Status
    {
        Forced,       ///< exactly one way to pay; `payment` holds it
        NeedsChoice,  ///< payable, more than one way; the caster picks (`payment.spend` stays empty)
        Insufficient, ///< the pool can't pay the mana; `shortfall` and `reasons` say how much is missing
        Unsupported,  ///< not a v1 cost; `reasons` are the `Cost::unsupportedReasons()` codes
    };

    Status status = Unsupported;
    /// Forced: the whole payment. Otherwise spend is empty. `life` is the `PayLife` total for every
    /// supported status (it is not a choice), 0 when Unsupported.
    PaymentChoice payment;
    /// The cost after commander tax and modifiers: what checkPayment() checks a chosen payment against.
    Cost effectiveCost;
    /// Unsupported: `cost:X`, `cost:Sac`, `cost:no-cost`, ... Insufficient: `short:W` per missing mana type
    /// (`short:generic` for generic mana), from the hybrid choice that misses least.
    QStringList reasons;
    int shortfall = 0; ///< Insufficient: how many more mana the pool needs
    bool needsTap = false; ///< the cost has `T`; the server half taps the source
    /// Advisory lines for the caster (never a refusal): `{S}` is paid with any mana, the pool doesn't know its source.
    QStringList notes;
};

/// The most generic mana any way of paying @p effectiveCost's hybrid and Phyrexian symbols owes: what Delve and
/// Improvise can pay at most.
int mostGenericOwed(const Cost &effectiveCost);

/**
 * Plans paying @p cost from @p pool. @p commanderTax is added as generic mana, then @p modifiers are
 * applied (applyCostModifiers; the caller picks which apply). v1 pays generic, WUBRG, C, two-colour hybrid,
 * twobrid (`2W`: two mana or one coloured), Phyrexian (`WP`: one coloured or 2 life), snow (`S`, any mana), `T`
 * and `PayLife<n>`; anything else is Unsupported. A plan that would pay Phyrexian life is never Forced. `C` shards need
 * colourless mana, generic takes any. Forced only when the coloured shards are fixed and the generic part can be paid
 * one way (one mana type left, or the pool total equals the cost); otherwise NeedsChoice with nothing chosen.
 * @p conversion widens what each type of mana may pay; the spend in the plan is the real mana.
 */
PaymentPlan planPayment(const Cost &cost,
                        const ManaPool &pool,
                        int commanderTax,
                        const QList<CostModifier> &modifiers = {},
                        const ManaConversion &conversion = {},
                        bool allowRollDice = false);

/**
 * Checks a payment the caster picked. Empty when @p chosen comes from @p pool and pays @p effectiveCost
 * exactly (mana and life); otherwise one line naming the problem (not in the pool, overpaid, underpaid,
 * wrong colour, wrong life, unsupported cost).
 */
QString checkPayment(const Cost &effectiveCost,
                     const ManaPool &pool,
                     const PaymentChoice &chosen,
                     const ManaConversion &conversion = {},
                     bool allowRollDice = false);

/// `BeholdExile<N/valid>` (CR 701.4): choose N matching permanents you control or cards in your hand and exile them.
struct BeholdExileCost
{
    int count = 1;
    ValidSelector selector;
    QString raw; ///< the part as written
};

/**
 * Takes the one `BeholdExile` additional cost out of @p modifiers so planPayment() prices the rest and the caller pays
 * it with a card pick. Nothing, with @p modifiers untouched (so the plan stays Unsupported), when there is none, more
 * than one, or its amount or selector can't be read.
 */
std::optional<BeholdExileCost> takeBeholdExile(QList<CostModifier> &modifiers);

/// W22-15: Parsed `ModeCost$` on a `SP$ Charm` mode SVar (Spree / Tiered).
struct ModeCostSpec
{
    bool present = false; ///< true when the mode link has `ModeCost$`
    bool valid = true;    ///< false when present but empty, unpayable, tap/untap, loyalty, or unknown
    Cost cost;
    QString raw;
    QStringList reasons;

    /// Parses `ModeCost$` on @p modeLink. Absent `ModeCost$` gives `present = false, valid = true`.
    static ModeCostSpec parse(const ScriptAbility &modeLink);
};

/// Returns a copy of @p ability with `ModeCost$` removed from its parameters.
ScriptAbility stripModeCost(const ScriptAbility &ability);

/// True when @p charm (`SP$ Charm`) references at least one `Choices$` SVar that carries `ModeCost$`.
bool charmHasModeCosts(const CardFace &face, const ScriptAbility &charm);

/// Folds the `ModeCost$` of each SVar named in @p chosenModes onto @p baseCost.
/// Validates each chosen name against `Choices$`, `face.svars`, `CanRepeatModes$`, and `ModeCostSpec::parse`.
Cost addModeCosts(const Cost &baseCost,
                  const CardFace &face,
                  const ScriptAbility &charm,
                  const QStringList &chosenModes,
                  QStringList *reasons = nullptr);

/// 20: @p baseCost with @p extra added @p times (Entwine, Escalate, Strive). A part paid more than once is folded into
/// one part of the whole count (`Discard<1/Card>` twice is `Discard<2/Card>`), so the payer is asked for it once.
Cost addExtraUseCost(const Cost &baseCost, const Cost &extra, int times);

} // namespace rules

#endif
