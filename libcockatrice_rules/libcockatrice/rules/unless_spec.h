// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_UNLESS_SPEC_H
#define COCKATRICE_RULES_UNLESS_SPEC_H

#include "card_script.h"
#include "cost.h"
#include "count_expr.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * `UnlessCost$` on an effect link: a player may pay a cost, and the effect happens only if they decline
 * (or, with `UnlessSwitched$ True`, only if they pay). The server asks the payer through an UNLESS_PAY prompt and
 * pays from their mana pool. Parsing only. Generic over every effect API: the link is checked and resolved without
 * the Unless parameters (see stripped()), so the effect's own handler never sees them.
 */
struct UnlessSpec
{
    enum class Payer
    {
        You,        ///< the caster (UnlessPayer$ You, or none given)
        Triggering, ///< the player the trigger event is about (TriggeredCardController, TriggeredPlayer)
        Targeted,   ///< the controller of the link's own target (UnlessPayer$ TargetedController; Counter's default)
        Any,        ///< UnlessPayer$ Player: any player may pay, asked in turn order; mana costs only
        /// L1a: any other player form `Defined$` reads (PlayerSpec): Remembered, Opponent, ChosenPlayer, Enchanted*,
        /// Triggered* ... The server resolves it with definedresolver::resolvePlayers; several players are asked in
        /// turn order until one pays.
        Defined
    };

    bool present = false; ///< the link has UnlessCost$
    /// the cost (or a part amount) names an SVar that reads `Count$ChosenNumber`, a number an earlier
    /// ChooseNumber link of the same resolve picks. The amount is known only when the plan reaches the link.
    bool readsChosenNumber = false;
    /// A part prices the cost from the card an earlier link of the same resolve chose or remembered
    /// (`DefinedCost_ChosenCard`, `DefinedCost_Remembered_Minus2`). Like readsChosenNumber, what is owed is known only
    /// when the plan reaches the link, so the link is planned late.
    bool pricesEarlierCard = false;
    /// The cost amount's SVar reads memory an earlier link of the same resolve produces
    /// (`Remembered$Amount`, `ChosenCard$...`, `Revealed$...`, `Imprinted$...`). The amount is known only once that
    /// link has run, so the link is planned late like readsChosenNumber.
    bool readsEarlierMemory = false;
    Cost cost; ///< the mana cost offered (a literal cost; empty when variable)
    /// `UnlessCost$ X` / `Y` with an SVar CountExpr reads. The generic mana amount is worked out
    /// from amountText when the unless is planned; cost stays empty.
    bool variable = false;
    QString amountText;
    Payer payer = Payer::You;
    bool activator = false; ///< UnlessPayer$ TriggeredActivator: only a SpellCast trigger knows the caster
    bool switched = false;  ///< UnlessSwitched$ True: the effect happens only when the payer pays
    /// G9a: the link came from fromTriggerCost(): a trigger's or chapter's own `Cost$`. Declining stops the whole
    /// chain, SubAbility links included.
    bool stopsChain = false;
    /// S3a2: `UnlessResolveSubs$ WhenPaid|WhenNotPaid`: the SubAbility$ chain runs only after the payer paid (or
    /// declined). `Always` (the default) runs it either way.
    enum class SubsRun
    {
        Always,
        WhenPaid,
        WhenNotPaid
    };
    SubsRun resolveSubs = SubsRun::Always;
    /// `UnlessPerCounter$ AGE`, only synthesised by the keyword expansion. The mana cost is owed
    /// once for each counter of that type on the source (including PutCounter links earlier in the same resolve).
    QString perCounter;
    /// With `perCounter`, how many times the pick-and-put payment of an AddCounter on another permanent is
    /// repeated (the counters on the source, set by the server when it plans the payment). Unused otherwise.
    int repeatPayments = 1;
    QStringList unsupported; ///< why the server does not automate it, as `unless:...` reasons
    /// UnlessPayer$ as written (`You` when none), the Defined$ of paymentLink().
    QString payerText;
    /// The cost is one non-mana part (`Discard<N/V>`, `Sac<N/V>`, `PayLife<N>`, `DamageYou<N>`, and for
    /// UNLESS-W24-6 `SubCounter<N/T>`, `AddCounter<N/T[/where]>`, `Return<N/V>`, `ExileFromGrave<N/V>`) with a
    /// literal amount (or an SVar one) and no mana, plus `Reveal<N/V>` and `tapXType<N/V>`. The payer pays it through
    /// paymentLink(), which the resolver runs before the effect.
    bool hasPart = false;
    CostPart part;
    /// G9b: a trigger's `Mandatory <part>`: the payer is not asked when they can pay, and pays.
    bool mandatory = false;
    /// G9c: a cost of several parts. `part` is the first non-mana part, `extraParts` the rest in cost order; `cost`
    /// then holds only the mana (`hasMana`), so one question covers the whole cost and every piece is paid or none.
    QList<CostPart> extraParts;
    bool hasMana = false;
    /// G9c: the SVar of a free X (`SVar:X:Count$xPaid`) in the cost: the payer picks it when asked, up to what they
    /// can pay, and the effect then reads it as the paid X. Empty when the cost has none.
    QString xText;
    /// t6-cost-trigger: the trigger root cost has an X mana shard (`Cost$ X R`) that is the paid X the payer announces
    /// (`SVar:X:Count$xPaid`). The mana is priced with that X once the payer has chosen it.
    bool manaX = false;
    /// The trigger root cost repeats a mana part `Mana<..\NumTimes>` and the link says `Announce$ NumTimes`:
    /// the payer announces the count (0 up to timesMax) when asked, the server records it as the paid X and prices the
    /// unit cost in `cost` that many times. @c timesMax is `AnnounceMax$` (-1 for none).
    bool manaTimes = false;
    int timesMax = -1;
    /// `Waterbend<N>` (CR 118.12 with the waterbend keyword action): the payer pays {N} generic with mana
    /// and/or by tapping untapped artifacts and creatures they control, each tapped permanent paying {1}. @c cost is
    /// the {N} mana alone; the server lowers it by the permanents the payer taps. Zero for every other cost.
    int waterbend = 0;

    /// G9c: every non-mana part, `part` first. Empty without hasPart.
    [[nodiscard]] QList<CostPart> allParts() const;

    /// G9c: the part's amount is an SVar (`X`, `Y`), worked out when the unless is planned, not a literal number.
    [[nodiscard]] static bool isVariableAmount(const CostPart &part);

    /// S3a2: whether the SubAbility$ chain after this link runs once the payer @p paid or declined.
    [[nodiscard]] bool subsRunWhen(bool paid) const
    {
        return resolveSubs == SubsRun::Always || (resolveSubs == SubsRun::WhenPaid) == paid;
    }

    [[nodiscard]] bool isSupported() const
    {
        return present && unsupported.isEmpty();
    }

    /// The cost is mana only (Ward pays nothing else).
    [[nodiscard]] bool manaOnly() const
    {
        return !hasPart;
    }

    /// The link that makes the payer pay part (Discard, Sacrifice, LoseLife or DealDamage with
    /// Defined$ payerText), so its picks, moves and undo are the effect handlers' own. Invalid without hasPart.
    [[nodiscard]] ScriptAbility paymentLink() const;

    /// G9c: one link per part, in cost order (see paymentLink()). A part whose amount is below one pays nothing.
    /// With @p payerId >= 0 (a Defined payer), every link names that one player (`RepeatEachPlayer:<id>`) instead of
    /// payerText, so a payer who is one of several only pays and picks their own cards.
    /// Which of a Forage part's two payments the links make (the payer's pick; the default is the Food).
    enum class ForageChoice
    {
        SacrificeFood,
        ExileThree,
    };
    [[nodiscard]] QList<ScriptAbility> paymentLinks(int payerId = -1,
                                                    ForageChoice forage = ForageChoice::SacrificeFood) const;
    /// The cost has a Forage part (the payer picks one of two payments).
    [[nodiscard]] bool hasForage() const;

    /// How a prompt names part (`discard a card`, `sacrifice 2 Creature`, `pay 3 life`). G9c: every
    /// part, joined with `, `.
    [[nodiscard]] QString partText() const;

    /// Reads the Unless parameters of @p link. A Counter link's payer defaults to the countered spell's controller
    ///, any other link's to the caster. With @p svars, a cost naming an SVar of the face (`X`) is
    /// read as a variable amount when CountExpr can evaluate it; one it can't is listed as `unless:cost:<name>:<why>`.
    static UnlessSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);

    /// @p link without UnlessCost$, UnlessPayer$, UnlessSwitched$ and UnlessResolveSubs$.
    static ScriptAbility stripped(const ScriptAbility &link);

    /// G9a: Forge's "you may pay <cost>. If you do, <the whole chain>" for the root link of a trigger or Saga chapter
    /// (`AB$ <api> | Cost$ <cost> | ...`). Returns the link without Cost$ and with `UnlessCost$ <cost> | UnlessPayer$
    /// You | UnlessSwitched$ True | UnlessTriggerCost$ <cost>`, so the Unless prompt, pool payment, paymentLink() and
    /// undo charge it. A link that is not `AB$`, or has no cost (or `0`), comes back unchanged apart from a dropped
    /// `Cost$ 0`. Never apply it to an activated ability offer: the activation already charged its cost.
    static ScriptAbility fromTriggerCost(const ScriptAbility &link);
};

/// t5b-cost-trigger: a cost selector naming the trigger event's source object(s) (`Card.TriggeredSource`). The payment
/// link hands them to the handler, which resolves them from the offer's record; the server makes such a cost payable
/// only while the source is still the same object, on the battlefield and controlled by the payer
/// (server_unless_cost.h).
bool isTriggeredSourceSelector(const QString &selector);

/// A cost written as a card's mana cost: `DefinedCost_Self`, `DefinedCost_ChosenCard`,
/// `DefinedCost_Remembered_Minus2` (the mana cost reduced by 2 generic) and `DefinedSACost_TriggeredSpellAbility`.
/// @p defined is the Defined$ word naming the card and @p reduce the generic mana taken off.
struct DefinedCostSource
{
    QString defined;
    int reduce = 0;
};

/// The card a `DefinedCost_*` / `DefinedSACost_*` part prices from, or nothing when @p kind is not one of those.
std::optional<DefinedCostSource> definedCostSource(const QString &kind);

} // namespace rules

#endif
