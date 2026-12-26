// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TARGET_SPEC_H
#define COCKATRICE_RULES_TARGET_SPEC_H

#include "card_script.h"
#include "player_spec.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * A `ValidTgts$` expression split into the players and the cards it allows, e.g. `Any`,
 * `Player`, `Opponent`, `Creature,Player`, `Creature.OppCtrl`. `Any` is any player plus a
 * creature, planeswalker or battle. Player terms other than `Player`, `Opponent`,
 * `Player.Opponent`, `Player.Other`, `Player.Opponent+Active`, `Player.withMoreLandsThanYou` and
 * `Opponent.withMoreLandsThanYou` are unsupported, as is anything the card selector can't evaluate.
 */
struct TargetSpec
{
    enum Players
    {
        None,
        Any,
        OpponentsOnly,
    };
    Players players = None;
    /// `Player.Opponent+Active`: the targeted player must also be the one whose turn it is.
    bool activeOnly = false;
    /// `Player.withMoreLandsThanYou` / `Opponent.withMoreLandsThanYou`: the targeted player must control more lands
    /// than the source's controller (serverrules::controlsMoreLandsThanYou). A plain player term in the same list
    /// lifts it, as it does for activeOnly.
    bool moreLandsThanYou = false;
    /// `Player.attackedWithCreaturesThisTurn` / `Opponent.attackedWithCreaturesThisTurn`: the targeted player must
    /// have declared an attack with a creature this turn (server_cast_restrictions reads the same record). A plain
    /// player term in the same list lifts it.
    bool attackedWithCreaturesThisTurn = false;
    /// `Player.LostLifeThisTurn`: the targeted player must have lost life this turn (the turn history's lifeLost,
    /// which the count reader already reads). A plain player term in the same list lifts it.
    bool lostLifeThisTurn = false;
    /// `Any.wasDealtDamageThisTurn`: the targeted player must have been dealt damage this turn (the turn history's
    /// damageTaken). The card side of the term reads marked damage, as `wasDealtDamageThisTurn` always has.
    bool wasDealtDamageThisTurn = false;
    /// `Player.wasDealtDamageThisTurnBySource` / `Player.wasDealtCombatDamageThisTurnBySource`: the targeted player
    /// must have been dealt damage (combat damage) this turn by the source itself (the turn history's damage record).
    /// A plain player term in the same list lifts it.
    bool dealtDamageBySource = false;
    bool dealtDamageBySourceCombat = false;
    /// `Player.hasMoreLife` / `Player.hasMoreLifeThanYou`: the targeted player must have more life than the source's
    /// controller, read as of activation (Keeper of the Flame). A plain player term in the same list lifts it.
    bool moreLifeThanYou = false;
    /// `Player.!TriggeredActivator` / `Opponent.!TriggeredActivator`: the targeted player may not be the one who
    /// activated the trigger. Only read inside a trigger whose event names the activator (script_support gates it);
    /// the server drops that player from the legal targets (server_card_effects playerTargetLegality).
    bool notTriggeredActivator = false;
    /// `Player.!CardOwner`: the targeted player may not be the source card's owner (Crown of Doom's GainControl).
    /// The server drops that player from the legal targets (server_card_effects playerTargetLegality).
    bool notCardOwner = false;
    /// `Player.!EnchantedBy`: the targeted player may not be enchanted by an Aura (Curse of Surveillance's Draw).
    /// The server drops an enchanted player from the legal targets (server_card_effects playerTargetLegality).
    bool notEnchantedBy = false;
    bool hasCards = false;
    ValidSelector cards;
    /// The terms that allow cards, as written (`Any` included).
    QStringList cardTerms;
    /// Parts the server can't evaluate, e.g. `Player.OpponentOf TriggeredPlayer+...` or `cmcLE3`.
    QStringList unsupported;

    /// @p allowCombatRefs: see ValidSelector::parse; a caller may pass it only when it fills the combat relations.
    /// @p allowY / @p allowNamedVar: see ValidSelector::parse; a caller may pass them only when it binds the SVar the
    /// selector names (`cmcLEY`, `cmcLEFoo`) at resolve.
    static TargetSpec parse(const QString &text,
                            bool allowX = false,
                            bool allowCombatRefs = false,
                            bool allowY = false,
                            bool allowNamedVar = false);

    /// parse() with X, Y and named SVar tests enabled, for a caller that binds the selector's variable from
    /// @p svars at resolve. A stat test against an SVar that is missing or unreadable is reported as unsupported,
    /// so the link stays manual instead of being accepted with an unbound value.
    /// @p allowAttackingRefs: see ValidSelector::parse; it keeps the attacking forms for a caller that reads the
    /// attacker's defender but not the source's own combat entry (a cost that sacrificed the source).
    static TargetSpec parseWithSVars(const QString &text,
                                     const QMap<QString, QString> *svars,
                                     bool allowCombatRefs = false,
                                     bool allowAttackingRefs = false);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
};

/**
 * `TargetsWithControllerProperty$`: a property the controller of a link's target must have, on top of the
 * `ValidTgts$` selector. `cmcLEcardsInGraveyard` (Forge's `cmcLECardsInGraveyard`) means the target's mana value is
 * at most the number of cards in its controller's graveyard (Drown in the Loch). Anything else is unsupported, so the
 * link stays manual rather than dropping the restriction.
 */
enum class ControllerProperty
{
    None,
    ManaValueAtMostGraveyard, ///< `cmcLECardsInGraveyard`
};

ControllerProperty parseControllerProperty(const QString &text);

/// Whether @p manaValue satisfies @p property for a controller with @p graveyardSize cards in their graveyard.
bool controllerPropertyMatches(ControllerProperty property, int manaValue, int graveyardSize);

/**
 * `TargetType$` of a stack-object link, shared by Counter, ChangeTargets and CopySpellAbility: which stack objects
 * the link may target, written as a comma list of alternatives (CR 701.6a). Each alternative is a base (`Spell`,
 * `Activated`, `Triggered`, and with the option `SpellAbility` = all three), dotted limits (`YouCtrl` / `YouDontCtrl`
 * / `OppCtrl`: whose stack object it is; `singleTarget` / `numTargets EQ1`, with the option; and, on `Spell`, card
 * words a spell's facts answer, like `Spell.nonCreature` or `Instant`) and `+` filters (`IsTargeting Self` /
 * `IsTargeting You`: the stack object targets the source card or the link's controller, with the option). Any other
 * word is listed in `unsupported`, so the link stays manual.
 */
struct StackTargetKinds
{
    enum class Kind
    {
        Spell,
        Activated,
        Triggered,
        Any ///< `SpellAbility`: a spell, an activated or a triggered ability
    };
    enum class Ctrl
    {
        Any,
        You,
        NotYou
    };
    enum class Targeting
    {
        None,
        Self,
        You
    };
    /// One comma-separated alternative: a kind, whose it must be, what a spell must be, and what it must target.
    struct Term
    {
        Kind kind = Kind::Spell;
        Ctrl ctrl = Ctrl::Any;
        bool hasSelector = false;
        ValidSelector selector;
        bool singleTarget = false; ///< `.singleTarget` / `.numTargets EQ1`
        int minTargets = 0;        ///< `.numTargets GE1`: it must have at least this many targets
        Targeting targeting = Targeting::None;
    };
    /// What a caller can enforce: a family that cannot run a form leaves it in @ref unsupported instead.
    struct Options
    {
        bool spellAbilityBase = false; ///< `SpellAbility` (a spell, an activated or a triggered ability)
        bool singleTarget = false;     ///< `.singleTarget` / `.numTargets EQ1`
        bool minTargets = false;       ///< `.numTargets GE1` (a stack object with one or more targets)
        bool isTargeting = false;      ///< `+IsTargeting Self` / `+IsTargeting You`
    };

    bool spell = false;
    bool activated = false;
    bool triggered = false;
    QList<Term> terms;
    QStringList unsupported;

    static StackTargetKinds parse(const QString &text, const Options &options);
    /// GCC can't use Options' member initializers in a default argument inside this class, so the plain form is an
    /// overload.
    static StackTargetKinds parse(const QString &text)
    {
        return parse(text, Options{});
    }

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty() && (spell || activated || triggered);
    }
    /// Whether a term admits @p kind (`Spell`, `Activated`, `Triggered`) whose controller is (@p youControl) the
    /// link's controller. The other constraints are ignored: the caller has no targets to judge yet.
    [[nodiscard]] bool allowsKind(const QString &kind, bool youControl) const;
};

/// The counterspell call sites keep their name for the same reader.
using CounterKinds = StackTargetKinds;

/**
 * `ValidAfterStack$ Ability.IsTargeting <selector>` of an effect link: the player target chosen for the link must
 * also satisfy the selector, read against the caster as of activation (Forge's Keeper of the Flame: "choose target
 * opponent who had more life than you as you activated this ability"). Only the player forms the shared target
 * picker can enforce are read; anything else is listed in @ref unsupported, so the link stays manual rather than
 * dropping the restriction.
 */
struct AfterStackTargets
{
    /// The zone a `HasCardsInHand_...` / `HasCardsInGraveyard_...` form counts in.
    enum class Counted
    {
        None,
        Hand,
        Graveyard,
    };
    bool written = false;
    /// The selector's player terms (base, turn, more lands, more life...). Not filled for the counted forms below.
    TargetSpec spec;
    /// A counted form (`HasCardsInHand_Card_GEY`): the cards counted in the target player's zone with @ref selector,
    /// how the count compares, and the amount as written (a number, or an SVar like `Y`).
    Counted counted = Counted::None;
    PlayerSpec::CountCompare compare = PlayerSpec::CountCompare::None;
    ValidSelector selector;
    QString amount;
    QStringList unsupported;

    /// @p svars: the face's SVars, to judge whether a written amount can be worked out.
    static AfterStackTargets parse(const QString &value, const QMap<QString, QString> *svars = nullptr);

    [[nodiscard]] bool isSupported() const
    {
        return written && unsupported.isEmpty();
    }
};

/// What the server knows about the stack object a `TargetType$` names.
struct StackTargetFacts
{
    QString kind;             ///< `Spell`, `Activated` or `Triggered`
    bool youControl = true;   ///< the link's controller controls it
    CardFacts card;           ///< a spell's facts, for the term's card words
    int targetCount = 0;      ///< arrows drawn from it
    bool targetsSelf = false; ///< one arrow points at the link's source card
    bool targetsYou = false;  ///< one arrow points at the link's controller
};

/// Whether a `TargetType$` alternative admits @p facts. An empty spec is the plain `Spell` Forge default.
bool targetTypeMatches(const StackTargetKinds &spec, const StackTargetFacts &facts);

/**
 * Why the `TargetMin$` / `TargetMax$` of a link that acts on each of its targets can't be read; empty when they can. A
 * bound is an integer, or an amount the server works out from the face's @p svars as it reads the targets (`X`,
 * `Count$Valid Creature`). An impossible pair (a maximum below 1 or below the minimum) is `targets:many`; an amount the
 * server can't count, or one that reads the targets themselves (`TargetedObjects$Amount`, also as the `X` of the
 * link's cost), is `expr:<api>.<key>`. Amounts of a trigger's event are judged where the trigger is known
 * (script_support.cpp).
 */
QStringList targetCountReasons(const ScriptAbility &ability, const QMap<QString, QString> &svars);

/**
 * How many targets a link takes: `TargetMax$` (default 1) and `TargetMin$` (Forge's default: 0 when the link may take
 * several targets, else 1). A bound written as an amount (`X`, `Count$Valid Creature`) is not an integer: it keeps its
 * default and its key is listed in @ref amounts, so the caller can work it out from the board (the valid-target
 * answer) or judge whether it can (targetCountReasons).
 */
struct TargetCountBounds
{
    int min = 1;
    int max = 1;
    QStringList amounts; ///< "TargetMin" / "TargetMax" when written as an amount
};

TargetCountBounds targetCountBounds(const ScriptAbility &ability);

/// True when the link may take more than one target.
bool mayTakeSeveralTargets(const ScriptAbility &ability);

/**
 * Why a link whose effect acts on one target player can't read its `ValidTgts$`; empty when it can. The selector must
 * name players only (no cards), and the link takes exactly one target (`TargetMin$` 1, `TargetMax$` 1). A refused
 * selector is `valid:<value>`; an unreadable count is `targets:many`.
 */
QStringList playerOnlyTargetReasons(const ScriptAbility &ability);

/**
 * `TgtZone$` of a targeted link, read once for every API that takes it (L6c): the zones the target is chosen in, as
 * Forge spells them (`Battlefield`, `Graveyard`, `Exile`, `Stack`). Any other word is listed in `unsupported`. Without
 * `ValidTgts$` the parameter names no target and is inert (`written` is false).
 */
struct TargetZones
{
    bool written = false;
    QStringList zones;
    QStringList unsupported;

    static TargetZones parse(const ScriptAbility &ability);

    [[nodiscard]] bool has(const QString &zone) const
    {
        return zones.contains(zone);
    }
};

/**
 * The zones @p api's `TgtZone$` may name (PER-API routing list): the zones its resolve can pick a target in, as Forge
 * spells them. One list read by the support check below and by the server's target pick, so a link is only offered as
 * automated when its target can really be chosen there. Empty when the API doesn't route `TgtZone$`: its family keeps
 * its own check (ChangeZone, Play, Copy...), or it stays manual.
 */
QStringList targetZoneRoute(const QString &api);

/**
 * Whether @p ability's `TgtZone$` is one the shared reader and the server's resolve understand for its API: the
 * written zones must all be in @ref targetZoneRoute, and Counter also needs its `TargetType$`. Other APIs keep their
 * own check, so this says no for them.
 */
bool targetZonesSupported(const ScriptAbility &ability);

/// The zones a link's target is chosen in when targetZonesSupported(): the written zones, as Forge spells them. Empty
/// otherwise, so the caller keeps its effect family's own answer.
QStringList targetZoneNames(const ScriptAbility &ability);

/**
 * Expands a reason that embeds a comma list of zone words into one reason per zone, each with the same tag prefix:
 * `zone:ChangeZone.Origin.Hand,Graveyard` becomes `zone:ChangeZone.Origin.Hand` and
 * `zone:ChangeZone.Origin.Graveyard`. A reason is one `category:detail` tag, and the coverage dump joins a face's
 * reasons with commas, so without this every zone after the first reads as a bare reason of its own (`Graveyard`) and
 * the report blames a tag no parser emits. A list whose first word carries no zone (a selector list, say) is kept as
 * written.
 */
QStringList attributedZoneReasons(const QStringList &reasons);

} // namespace rules

#endif
