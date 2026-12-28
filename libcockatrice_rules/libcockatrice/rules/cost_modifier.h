// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COST_MODIFIER_H
#define COCKATRICE_RULES_COST_MODIFIER_H

#include "card_script.h"
#include "cost.h"
#include "count_expr.h"
#include "spell_ability_selector.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What one `S:Mode$ ReduceCost` or `S:Mode$ RaiseCost` line does to what a spell or ability costs
 * (docs/forge-rules.md, "Mana and costs"). Parsing and pure arithmetic only: deciding which modifiers apply to
 * which spell, and showing the result in PayCost, is the server's job. A modifier with reasons is not safe to apply
 * blindly (conditions, amounts counted at cast time); the caller leaves its cards manual.
 */
struct CostModifier
{
    enum class Kind
    {
        Reduce,
        Raise,
    };
    enum class Applies
    {
        Any,          ///< no `Type$` and no `ValidSpell$`
        Spell,        ///< `Type$ Spell`
        Ability,      ///< `Type$ Ability`, or `ValidSpell$ Activated...`
        SpecialAction ///< `Type$ Foretell` or `ValidSpell$ Static...`: a special action, never a spell or ability
    };

    /// Which special action a cost static prices. Only meaningful when applies == Applies::SpecialAction.
    enum class SpecialActionKind
    {
        Any,      ///< no specific kind named (e.g. generic `ValidSpell$ Static...`)
        Foretell, ///< `Type$ Foretell` â only discounts the foretell special action
        Plot,     ///< `ValidSpell$ Static.Plotting` only discounts the plot special action
        Unlock,   ///< `ValidSpell$ Static.Unlock` only prices unlocking a Room door (parse only)
        MorphUp,  ///< `ValidSpell$ Static.MorphUp` â only discounts turning a morph face up
    };

    enum class Activator
    {
        Any,        ///< no `Activator$`
        You,        ///< `You`: the controller of the static
        Opponent,   ///< `Opponent`, `Player.Opponent`
        YouActive,  ///< `You.Active`: the controller of the static, during their own turn
        Active,     ///< `Player.Active`: whoever is the active player
        NotActive,  ///< `Player.!Active`: whoever is not the active player
        Remembered, ///< `Player.IsRemembered`: a player the hosting effect remembers (Will Kenrith, Academy Loremaster)
        EnchantedBy, ///< `Player.EnchantedBy`: the player the static's Aura source enchants (Curse of Silence)
        Other,       ///< anything else, kept in activatorText
    };

    Kind kind = Kind::Reduce;
    Applies applies = Applies::Any;
    SpecialActionKind specialActionKind = SpecialActionKind::Any;
    Activator activator = Activator::Any;
    QString activatorText;
    ValidSelector validCard; ///< `ValidCard$`; every card when absent
    QString validCardText;
    QString validSpell; ///< `ValidSpell$` as written (`Activated.Equip`)
    /// The shared spell/ability selector for `ValidSpell$ Spell.<prop>` / `Activated.<prop>` (and unions of them).
    /// The server judges it against the spell or ability it is pricing; a form it cannot read keeps the reason.
    SpellAbilitySelector validSpellSelector;
    /// `ValidSpell$` is a readable union of a spell and an ability filter. Only its spell half is priced, so @ref
    /// reasons names the filter and the static stays manual, while @ref pricesSpells can still hold.
    bool abilityHalfUnpriced = false;
    QString affectedZone; ///< `AffectedZone$` as written; empty means the default
    /// Reduce: how many times `colors` (or one generic mana when there is none) is removed. Raise: the
    /// extra generic mana. Always 0 when amountReason is set.
    int amount = 0;
    /// `Amount$ X` where X is a count the server can evaluate at cast time (COST-S1): the caller evaluates
    /// `count` against the board of the static's source and stores the result in `amount`. Never set together
    /// with an amount reason.
    bool counted = false;
    CountExpr count;
    /// A count a cost static reads that a BoardView doesn't carry; the server takes it when it prices the cost and
    /// stores `tallyTimes` times the result in `amount`.
    enum class Tally
    {
        None,
        CommanderCasts,      ///< `Count$CommanderCastFromCommandZone`: earlier casts of the commander being priced
        TotalCommanderCasts, ///< `Count$TotalCommanderCastFromCommandZone`: casts of all your commanders
        OpponentsAttacked,   ///< `PlayerCountPropertyYou$OpponentsAttackedThisTurn`: distinct opponents your creatures
                             ///< attacked
        Zones,               ///< `Count$ValidGraveyard,Exile <sel>`: matching cards across tallyZones
        SharedTypesExiled,   ///< `Count$TypesSharedWith ValidExile Card.ExiledWithSource`: card types the spell being
                             ///< priced shares with the cards exiled with the static's source
        TargetedObjects,     ///< `TargetedObjects$Amount`: targets of the spell being priced (needs Relative$)
        TargetedObjectsDistinct, ///< `TargetedObjectsDistinct$Amount`: different objects it targets (needs Relative$)
    };
    Tally tally = Tally::None;
    int tallyOffset = 0;    ///< `/Minus.N`: added to the tally before it is clamped at 0 (target counts only)
    int tallyTimes = 1;     ///< a `/Twice` or `/Times.N` suffix
    QStringList tallyZones; ///< `Battlefield`, `Graveyard`, `Exile`, `Hand`; at least one of the last two
    ValidSelector tallySelector;
    bool tallyFiltered = false; ///< `TargetedObjectsDistinct$Valid <sel>`: only targets matching tallySelector count
    /// `Color$`: shards removed (reduce) or added (raise), amount times. When set, amount does not add generic mana.
    ManaCost colors;
    /// Raise: the mana shards of `Cost$` (`B`), added once.
    ManaCost addMana;
    /// Raise with both `Cost$` mana and `Amount$`: the amount counts how many times `addMana` is added, and it adds no
    /// generic mana of its own (Officious Interrogation: {W}{U} more for each target beyond the first).
    bool scaleAddMana = false;
    /// Raise: the non-mana parts of `Cost$` (`PayLife<3>`) added as written.
    QList<CostPart> extraParts;
    /// The X in `colors`, `addMana` or `extraParts` is the payer's announced X (`SVar:X` is absent or
    /// `Count$xPaid`, as on Foggy Swamp Visions). False when the card works X out itself (Liesa's
    /// `PayLife<X>` with `Count$CommanderCastFromCommandZone`): that X is not announced and stays for the player.
    bool xPartsAreAnnounced = true;
    bool ignoreGeneric = false; ///< `IgnoreGeneric$ True`: coloured reduction never reduces generic mana
    int minMana = 0;            ///< `MinMana$`: the result keeps at least this much mana value
    /// SetCost RaiseTo$ True | Amount$ N: every spell costs at least N, applied after all other cost changes.
    bool minimumTotal = false;
    /// Reduce: this pays generic mana of the total cost (a card exiled for Delve, an artifact tapped for Improvise)
    /// instead of making the spell cheaper, so it comes after every minimum. Made by the payment, never parsed.
    bool paysGeneric = false;
    /// KW-HARMONIZE: this reduction is paid by tapping one creature the payer controls; `amount` is that creature's
    /// power, read from the board when the cost is paid. Made by fromHarmonizeTap, never parsed from a script.
    bool tapCreatureForPower = false;
    /// COST-COND: `IsPresent$` / `CheckSVar$` (and the named `Condition$`s), measured by the server when it prices the
    /// cost, against the board of the static's source. Not conditional when none of those parameters is written.
    StaticCondition condition;
    /// CS5: `OnlyFirstSpell$ True`: applies only while the activator has cast no earlier spell this turn that matches
    /// `ValidCard$`. The server counts them from the turn's cast history; truncated history vetoes automatic pricing.
    bool onlyFirstSpell = false;
    /// `Relative$ True`: the amount is read against the spell being priced (its controller, its targets, what was paid
    /// for it) instead of the static's host. The server prices a board count from the caster's side and leaves out the
    /// spell itself, which the turn's cast history already holds.
    bool relative = false;
    /// COST-COND: `ValidTarget$`: the modifier applies when the spell or ability targets something that matches. The
    /// server prices it from the arrows drawn so far; with none drawn yet the cost may still change.
    bool hasValidTarget = false;
    ValidSelector validTarget;
    QString validTargetText;
    /// `ValidTarget$Spell...`: the target must be a spell on the stack, not a permanent with the same types.
    bool validTargetSpellOnly = false;
    /// `ValidTarget$ Player.EnchantedBy`: the target must be the player the static's source is attached to (an Aura
    /// enchanting a player). It is a player word, not a card selector, so the server matches it against the arrows'
    /// player targets instead of ValidSelector.
    bool validTargetEnchantedPlayer = false;
    /// `ValidTarget$ You,...`: the target may be the static's controller (a player word, matched on player arrows).
    bool validTargetController = false;
    /// `UnlessValidTarget$ True`: the other way round, the modifier applies when no target matches ValidTarget$
    /// (Mavinda: {8} more unless the spell targets a creature you control).
    bool unlessValidTarget = false;
    /// `ForEachShard$ Black` (Drought): once for each symbol of this colour letter in the cost being priced. How often
    /// isn't worked out (the line keeps its reason); a cost without such a symbol isn't touched. Empty for none.
    QString forEachShard;
    /// Why this can't be applied unconditionally: `amount:X`, `cond:IsPresent`, `valid:cmcLE3`, ...
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }
    /// Whether the server can price a spell with this: it reads all of it, or all but the ability half of a union.
    [[nodiscard]] bool pricesSpells() const
    {
        return reasons.isEmpty() || (abilityHalfUnpriced && reasons.size() == 1);
    }

    /// Parses an `S:` line with `Mode$ ReduceCost` or `RaiseCost`. kind-less (not valid) otherwise: check
    /// isCostModifier first. @p svars resolves `Amount$ X` when the SVar is a plain integer. A parameter that isn't
    /// read here is a reason: it may be a condition.
    static CostModifier parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});

    /// Parses the supported `SetCost RaiseTo$ True | Type$ Spell | Amount$ N` form (Trinisphere). Other forms get
    /// reasons and remain manual.
    static CostModifier parseSetCost(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
    static bool isCostModifier(const ScriptAbility &ability);

    /// Everything that keeps a ReduceCost/RaiseCost static manual: parse() reasons, an activator the server can't read
    /// and a `ValidSpell$` filter on a spell. Empty when the server prices it. Shared by a printed static and the
    /// static a `DB$ Effect` hosts, so the two are judged alike.
    static QStringList staticReasons(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});

    /// REDUCE-COST: an activated ability's own `ReduceCost$ X` (an integer, or an SVar naming a count such as
    /// `Count$Valid Creature.Legendary+YouCtrl`): this ability costs that much generic mana less. Empty
    /// (no reasons, amount 0) when the ability has no such param; reasons when it can't be read (counts of the
    /// target, a word such as `Monarch`). The text after a `:` is Forge's description and is ignored.
    static CostModifier fromAbilityParam(const ScriptAbility &ability, const QMap<QString, QString> &svars);

    /// KW-AFFINITY: `Affinity:<Valid>[:description]` (CR 702.41): this spell costs {1} less for each matching permanent
    /// its caster controls. A counted generic reduction (the usual floor at zero applies). @p isAffinity tells whether
    /// the line is an Affinity keyword at all. Reasons when the type selector is not understood.
    static CostModifier fromAffinityKeyword(const QString &line, bool *isAffinity = nullptr);

    /// FLASH-FOR-A-PRICE: `MayFlashCost:<n>` is a `{n}` generic raise, charged only when @p needsFlash (the cast is
    /// outside the caster's sorcery timing). @p isMayFlash tells whether @p line is the keyword at all; a cost that
    /// is not a plain number is unsupported (the card stays manual) rather than free.
    static CostModifier fromMayFlashKeyword(const QString &line, bool needsFlash, bool *isMayFlash = nullptr);

    /// KW-HARMONIZE: a generic reduction of @p power, paid by tapping one creature the payer controls (the power is
    /// read by the server; 0 or less changes nothing).
    static CostModifier fromHarmonizeTap(int power);
    /// KW-EMERGE (CR 702.119): the spell costs @p manaValue less generic mana, the mana value of the creature
    /// sacrificed for it. Made by the payment once the sacrifice is picked, never parsed from a script.
    static CostModifier fromEmergeSacrifice(int manaValue);

    /// CAST-AFFINITY: `Mode$ Continuous | AffectedZone$ Stack | AddKeyword$ Affinity:<Valid> | Affected$ Card.CastSa
    /// Spell.MayPlaySource` ("if you cast it this way, it has affinity for ..."): the Affinity keyword line a spell
    /// cast through the same effect's play permission gains. Empty for any other static or an affinity that can't be
    /// counted.
    static QString castAffinityOf(const ScriptAbility &ability);

    /// Every ReduceCost/RaiseCost static of a face, in order.
    static QList<CostModifier> fromFace(const CardFace &face);
};

/**
 * Applies @p modifiers to @p cost: all raises first, then all reductions (rule 601.2f), so a reduction
 * can eat a raise. Generic mana never goes below zero; reductions with `Color$` remove matching
 * coloured shards, then generic mana (unless IgnoreGeneric$); a raise adds generic mana and the
 * coloured shards of its `Cost$`/`Color$`, and any non-mana parts. X, hybrid and Phyrexian shards
 * are left alone. Minimums (`MinMana$`, SetCost) come next, and what pays generic mana (paysGeneric) last. `noCost`
 * costs are returned unchanged. The caller picks which modifiers apply.
 */
Cost applyCostModifiers(const Cost &cost, const QList<CostModifier> &modifiers);

} // namespace rules

#endif
