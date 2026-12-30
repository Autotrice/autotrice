// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef RULES_PLAYER_SPEC_H
#define RULES_PLAYER_SPEC_H

#include "valid_selector.h"

#include <QString>

namespace rules
{

/**
 * PLAYER-SUBJECTS S1: the player-valued `Defined$` forms the server resolves, parsed once. The server reads it in
 * definedresolver::resolvePlayers. Parse-time only: no state, nothing to serialize or undo. A form the parser does
 * not know is Unsupported and the resolver refuses it (it never means "every opponent").
 */
struct PlayerSpec
{
    enum class Kind
    {
        Unsupported,
        You,          ///< `You`
        Each,         ///< `Player`
        Opponents,    ///< `Opponent`, `Player.Opponent`, `Player.Other`: every player but the caster
        ChosenPlayer, ///< the player an earlier ChoosePlayer picked
        /// `ChosenCardController`: the controller of the card an earlier ChooseCard link chose (a spell's chosen
        /// cards die with the plan, so the source permanent's stored ones are the fallback).
        ChosenCardController,
        Promised,           ///< `Promised`: the opponent the caster promised the gift to (gift_spec.h)
        RememberedPlayer,   ///< the player this RepeatEach iteration is on (repeat_each.h)
        RememberedPlayers,  ///< `Remembered`: players a RememberDiscardingPlayers$ Discard saw discard (Draw)
        TargetedController, ///< whose zone the link's single target is in
        TargetedOwner,      ///< `TargetedOwner`: the owner of the link's single targeted card
        TargetedPlayer,     ///< `Targeted` / `TargetedPlayer`: the earlier link's single targeted player
        /// `TargetedAndYou`: the link's targeted player, then the caster ("you and target opponent each create").
        TargetedAndYou,
        /// `NonTargeted`: every player in the game except the player this link targets (Death by Dragons: "each player
        /// other than target player"). The link must take that player target itself (script_support checks it).
        NotTargetedPlayer,
        /// `NonTargetedController`: every player except the controller of this link's target (Fractured Identity:
        /// "each player other than its controller"). A targeted player counts as its own controller.
        NonTargetedController,
        /// `.Chosen,You`: the player an earlier ChoosePlayer picked, then the caster ("you and that player each").
        ChosenAndYou,
        TargetedOrController, ///< `TargetedOrController`: the targeted player, or the targeted card's controller
        /// `ParentTargetedController`: the controller of the parent link's single target (a card's controller, or
        /// the targeted player itself). Read only behind a lone parent target, like `ParentTarget`.
        ParentTargetedController,
        /// `ImprintedController` / `ImprintedOwner`: the controller / owner of the cards the source imprinted
        /// (an earlier link of this resolve, or what the permanent kept from an earlier one).
        ImprintedController,
        ImprintedOwner,
        /// R3b2: `RememberedOwner` / `RememberedController`: the owner, or the controller, of the cards this chain
        /// remembered (one player each; several remembered cards must agree). `NonRememberedController` /
        /// `OppNonRememberedController` are the complement (every player, or every opponent, not among them).
        RememberedOwner,
        RememberedController,
        /// `Player.IsRemembered` / `Opponent.IsRemembered` / `Opponent.!IsRemembered`: a player in the remembered
        /// set, kept to the form's base and dropped when negated.
        IsRemembered,
        TriggeredPlayer,         ///< the offered trigger's event player
        TriggeredActivator,      ///< the player who cast the spell or activated the ability
        TriggeredCardController, ///< the controller of the triggering card
        TriggeredCardOwner,      ///< the owner of the triggering card
        /// `TriggeredCardOpponent`: every opponent of the triggering card's controller ("each of that player's
        /// opponents"). Several players, like Opponents.
        TriggeredCardOpponent,
        /// `NonTriggeredCardController`: every player but the controller of the triggering card ("any other
        /// player"). Several players.
        NonTriggeredCardController,
        /// `NonTriggeredCardOwner`: every player but the owner of the triggering card ("each other player").
        /// Several players.
        NonTriggeredCardOwner,
        /// `TriggeredAttackerOwner`: the owner of the attacking creature (the record's attacker).
        TriggeredAttackerOwner,
        /// `TriggeredTargetController`: the controller of the thing the trigger's effect was aimed at - the damaged
        /// player, the controller of the damaged permanent, or the host an Aura became attached to.
        TriggeredTargetController,
        TriggeredDefendingPlayer,    ///< the player (or planeswalker controller) an attacker is attacking
        TriggeredAttackerController, ///< the controller of the attacking creature
        TriggeredTarget,             ///< the player a DamageDone trigger's damage went to
        /// `TriggeredTargets`: every player a DamageAll / DamageDoneOnce trigger's damage went to (the plural record
        /// list), e.g. Dig's "each of those opponents".
        TriggeredTargets,
        /// `TriggeredOpponentVotedSame` / `TriggeredOpponentVotedDiff`: the trigger controller's opponents who voted
        /// for a choice the controller also voted for (Same) or for none the controller voted for (Diff) in the vote a
        /// Vote trigger is about. Several players (possibly none).
        TriggeredOpponentVotedSame,
        TriggeredOpponentVotedDiff,
        /// `TriggeredSourceController`: the controller of the object that dealt a DamageDone trigger's damage, or of
        /// the spell or ability a BecomesTarget trigger is about, as recorded when it happened (last known, CR 608.2h)
        TriggeredSourceController,
        /// `TriggeredCauseController`: the controller of the spell or ability that caused the event (the discard a
        /// Discarded trigger is about), recorded when it happened.
        TriggeredCauseController,
        /// `TriggeredBlockerController`: the controller of the creature that blocked, as recorded when the block was
        /// declared (last-known: the blocker may have left or changed controller since)
        TriggeredBlockerController,
        /// `OppNonTriggeredTarget`: the trigger controller's opponents except the player the damage went to ("each
        /// other opponent"). Several players, so it is not a usesTriggered() form (ChangeZone wants one player).
        OppNonTriggeredTarget,
        /// ENCHANTED-PLAYER: `EnchantedPlayer` (or `Player.EnchantedBy`), a Curse's directly-attached player
        /// (enchantedPlayerId, PR #665). Forge's card scripts use this only on `K:Enchant:Player` Auras; one never also
        /// has a host permanent (server_card.h's enchantedPlayerId and parentCard are mutually exclusive), so there is
        /// no fallback.
        EnchantedPlayer,
        EnchantedController, ///< the controller of the permanent the source (an Aura) is attached to
        EnchantedOwner,      ///< the owner of the permanent the source (an Aura) is attached to
        /// `OriginalHostController`: the controller of the card the ability was originally printed on (R6a's
        /// OriginalHost, read from the granted ability token's grantor).
        OriginalHostController,
        EquippedController, ///< the controller of the permanent the source (an Equipment) is attached to
        EquippedOwner,      ///< the owner of the permanent the source (an Equipment) is attached to
        /// D4: `Player.lifeEQX` read with SVar X = `PlayerCountPlayers$HighestLifeTotal`: every player tied for the
        /// highest life total. The parser can't see the SVar, so script_support accepts the form only for the APIs and
        /// X values the server resolves this way; anywhere else it stays refused.
        HighestLife,
        /// `Player.OpponentOf <player>`: every opponent of the player that form names (the resolver parses it).
        OpponentOf,
        /// `Player.CardsInHandAtBeginningOfTurn` (negated: `!CardsInHandAtBeginningOfTurn`): the players who had a card
        /// in hand (none, when negated) as this turn began, read from the turn history.
        CardsInHandAtTurnStart,
        /// `Player.LostLifeThisTurn`: the players who lost life this turn, read from the turn history.
        LostLifeThisTurn,
        /// `Player.TappedLandForManaThisTurn`: the players who tapped a land for mana this turn, read from the turn
        /// history.
        TappedLandForManaThisTurn,
        /// `Player.attackedBySourceThisTurn`: the players the ability's source attacked this turn, read from the
        /// turn history (an attacker is recorded by its identity and zone-change count).
        AttackedBySourceThisTurn,
        /// `Player.lifeEQ<N>`: the players whose life total is exactly N. (`lifeEQX` is HighestLife above: the SVar
        /// is what names X, which the parser cannot see.)
        LifeEquals,
        /// `Player.withMoreLandsThanYou` / `Opponent.withMoreLandsThanYou` (also `Player.Opponent+...`): the players
        /// who control more lands than the source's controller. `opponentsOnly` keeps it to the caster's opponents.
        MoreLandsThanYou,
        /// `Player.hasMoreLife` / `Player.hasMoreLifeThanYou`: the players whose life total is higher than the
        /// source's controller's. `opponentsOnly` keeps it to the caster's opponents.
        MoreLifeThanYou,
        /// `SourceController` / `Player.SourceController`: the controller of the ability's source (a spell: the
        /// caster).
        SourceController,
        /// `CardOwner` / `Player.CardOwner`: the owner of the ability's source card.
        CardOwner,
        /// `ActivePlayer` / `Player.ActivePlayer`: the player whose turn it is.
        ActivePlayer,
        /// `NextPlayerToYourRight`: the seat to the caster's right (the seat before it in turn order).
        NextPlayerToYourRight,
        /// `NextOpponentToYourLeft`: the seat to the caster's left (the seat after it in turn order), e.g. the
        /// player who copies a spell in Barroom Brawl.
        NextOpponentToYourLeft,
        /// `ChoosingPlayer`: the player making the choice, when the resolve records one; the caster otherwise.
        ChoosingPlayer,
        /// `Player.IsCorrupted` / `Opponent.IsCorrupted`: the players with three or more poison counters.
        IsCorrupted,
        /// `Player.MaxSpeed` / `Player.!MaxSpeed`: the players at (or not at) the highest speed, 4.
        AtMaxSpeed,
        NotAtMaxSpeed,
        /// `Player.isMonarch`: the player holding the monarch designation (a game-wide one, so at most one player).
        IsMonarch,
        /// `Player.NotedFor<name>`: the players a Bookkeeping `NoteCards$ Self | NoteCardsFor$ <name>` link noted and a
        /// `ClearNotedCardsFor$` link has not cleared yet (the game keeps one set per name). The name is @ref
        /// notedName.
        NotedFor,
        /// `Player.controlsCreature.<selector>`: the players controlling a creature matching `selector`.
        ControlsCreature,
        /// `Player.controlsPermanent.<selector>`: the players controlling a permanent matching `selector`.
        ControlsPermanent,
        /// `Player.withMostType<Type>`: the players controlling the most permanents matching `selector`. The `Only`
        /// spelling (`withMostTypeCreatureOnly`) names one only when no one is tied.
        MostOfType,
        /// `Player.withMostCardsInHand`: the players holding the most cards.
        MostCardsInHand,
        /// `Player.HasCardsInHand.<selector>`: the players holding a matching number of cards (a count comparison
        /// when the form carries `_GE1` / `_EQ0` / `_LE2`).
        HandCount,
        /// `A & B`: every player the parts name, in order, once. Parsed only when each part is `You` or a
        /// Triggered* form, so a chain-target combination (`Targeted & You`) keeps its own slice.
        Combined
    };

    Kind kind = Kind::Unsupported;
    QString form;          ///< the value as written, trimmed
    int rememberedId = -1; ///< RememberedPlayer: the iteration's player id
    /// OpponentOf: the player form whose opponents are named (`Player.OpponentOf TriggeredCardController`).
    QString innerForm;
    /// NotedFor: the note's name (`Discard` in `Player.NotedForDiscard`).
    QString notedName;
    /// MoreLandsThanYou: only the caster's opponents (`Opponent.withMoreLandsThanYou`), not every player.
    /// RememberedController: `OppNonRememberedController` complements over the opponents only.
    bool opponentsOnly = false;
    /// IsRemembered: `Opponent.!IsRemembered` keeps the players *not* in the remembered set.
    /// RememberedController / RememberedOwner: `NonRememberedController` is the complement of the named set.
    bool negated = false;
    /// The player base of a property form: `Player.X` is every player, `You.X` you, `Opponent.X` your opponents
    /// (ControlsCreature / ControlsPermanent / IsCorrupted read it; the other kinds name their player themselves).
    Kind base = Kind::Each;
    /// ControlsCreature / ControlsPermanent: the permanent the player must control.
    /// MostOfType: the permanents counted.
    ValidSelector selector;
    /// MostOfType: the `Only` spelling, which names a player only when no one is tied for the most.
    bool uniqueOnly = false;
    /// MostOfType: the `_EQX` spelling (`Player.controlsCreature_EQX`), which names the players with the fewest
    /// matching permanents instead of the most. Every tied player is named.
    bool fewest = false;
    /// MostCardsInHand: the `withFewerCardsInHandThanMost` spelling (`RepeatPlayers$ Player.HasCardsInHand_Card_LTX`
    /// where X is the highest hand size): the players NOT tied for the most cards in hand.
    bool belowMost = false;
    /// HighestLife: the `withLowestLife` spelling, which names the players tied for the lowest life total instead.
    bool lowestLife = false;
    /// LifeEquals: the life total compared with.
    int amount = -1;
    /// A trailing count on a player property (`controlsCreature.White_GE1`, `HasCardsInHand_Card_EQ0`,
    /// `controlsPermanent.Elf_LE2`): how many matching cards the player must have.
    enum class CountCompare
    {
        None,    ///< no suffix: at least one (the property alone)
        AtLeast, ///< `_GE<n>`
        AtMost,  ///< `_LE<n>`
        Exactly, ///< `_EQ<n>`
    };
    CountCompare countCompare = CountCompare::None;
    int countAmount = 0;
    /// A count a player form compares with another player's (`Player.OpponentOf TriggeredPlayer+
    /// withMoreCreaturesThanTriggeredPlayer`): what is counted on each side.
    enum class CompareCount
    {
        None,
        Creatures,          ///< creatures on the battlefield
        Lands,              ///< lands on the battlefield
        Life,               ///< life total
        CardsInHand,        ///< cards in hand
        CreatureCardsInYard ///< creature cards in the graveyard
    };
    /// The count the form compares, or None.
    CompareCount compareCount = CompareCount::None;
    /// True for the `hasFewer...` spelling: the player must have fewer than the reference, not more.
    bool compareFewer = false;
    /// The player form the count is compared with (`...ThanTriggeredPlayer` -> `TriggeredPlayer`).
    QString compareToForm;
    /// Combined: the parts, in the order written.
    QList<PlayerSpec> parts;
    /// `Player.Opponent+controlsLegendary.Creature_EQ0+controlsPlaneswalker_LE0`: further counted board properties
    /// the player must also satisfy (this spec's own kind / selector / count is the first). Each entry carries only its
    /// kind, selector and count; the base is the spec's own.
    QList<PlayerSpec> allOf;

    static PlayerSpec parse(const QString &value);

    /// `RememberedOwner.Opponent` / `RememberedController.Opponent`: the opponents among the players an earlier link
    /// remembered ("the opponents who did it"). Read only as an `EffectOwner$` word, over a set of players alone.
    static bool isRememberedOpponentWord(const QString &value);
    /// True when the form carries a count comparison. The plain player resolver (definedresolver) ignores it, so
    /// only the target picker, which enforces it, reads such a form.
    bool hasPlayerCompare() const
    {
        return compareCount != CompareCount::None;
    }
    /// review-G1: the parts of an `A & B` player value (Forge's joiner, as `parse` reads it into Combined), each
    /// trimmed. Empty when the value has no joiner or one side is empty. A reader whose parts are not PlayerSpec words
    /// (the replacement-only `Replaced*` words) splits through this so there is one joiner.
    static QStringList joinedParts(const QString &value);
    /// review-G1: true for the plain "every opponent" words (`Opponent`, `Player.Opponent`, `Player.Other`). A
    /// property on an opponent base (`Opponent.withMoreLandsThanYou`) names some opponents only, so it is false.
    bool isOpponentsOnly() const
    {
        return kind == Kind::Opponents;
    }
    /// review-G1 (#4426): true for a form built on the opponents and narrowed by a property
    /// (`Opponent.withMoreLandsThanYou`, `Opponent.IsCorrupted`, `OppNonRememberedController`), not the plain
    /// every-opponent words: the chooser gates and the server's chooser reader both refuse it.
    bool isNarrowedOpponents() const
    {
        return !isOpponentsOnly() && (opponentsOnly || base == Kind::Opponents);
    }
    /// True for the Triggered* kinds, which read the offered trigger's event record.
    bool usesTriggered() const;
    /// True when the form names at most one player an effect can act for: not a form the parser does not know,
    /// and not one that is always several players (`Player`, `Opponent`, `OppNonTriggeredTarget`). The server's
    /// shared chooser (defined_choosers.h) refuses the same kinds; whether the one player exists is decided at
    /// resolve. Effects that act for one player read their `Defined$` through this.
    bool namesOnePlayer() const;
    /// `ValidLibrary Card.TopLibrary+ControlledBy <P>` / `...OwnedBy <P>`: a card selector that really names the
    /// top card of one player's library. Returns the player form <P> (which namesOnePlayer accepts), or an empty
    /// string for any other `Defined$` value. <P> says whose library the card comes from, not who acts on it.
    static QString topOfLibraryPlayer(const QString &defined);
    /// OWNED-BY: true for the forms matchesOwner answers; any other form stays unsupported in `OwnedBy <spec>`.
    bool namesOwner() const;
    /// OWNED-BY: whether the owner the facts name is one of the players this spec names, with the same meaning the
    /// words have everywhere else. Unknown (never No) when the facts don't carry the owner or an id the spec reads.
    Match matchesOwner(const CardFacts &facts) const;
};

} // namespace rules

#endif
