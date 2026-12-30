// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_DAMAGE_DONE_H
#define COCKATRICE_RULES_TRIGGER_DAMAGE_DONE_H

#include "../card_script.h"
#include "../static_condition.h"
#include "../valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// What the server can say about the player a damage event hit, for the player properties `ValidTarget$` may name.
struct DamagePlayerFacts
{
    bool controlledByYou = false;     ///< the damaged player is the trigger's controller
    bool isDefendingPlayer = false;   ///< the damaged player is the defending player (combat damage)
    bool attackedYouLastTurn = false; ///< it attacked the controller during its own last turn
    bool enchantedByWatcher = false;  ///< the watcher (an Aura) enchants it (`Player.EnchantedBy`)
    bool isRemembered = false;        ///< the watcher or its Effect remembered it (`Player.IsRemembered`)
    /// the card that granted (or printed) the trigger remembered it (`Player.OriginalHostRemembered`)
    bool originalHostRemembered = false;
    bool moreLandsThanYou = false;    ///< it controls more lands than the trigger's controller
    bool counterCountKnown = false;   ///< the count of the asked counter kind is known
    int counterCount = 0;             ///< counters of the asked kind on it
};

/// What a damage trigger's `ValidSource$` / `ValidTarget$` accepts: comma-separated alternatives, each either a
/// player word (`Player`, `You`, `Opponent`, `Player.Opponent`, `Player.TriggeredDefendingPlayer`) or a card
/// expression ValidSelector reads.
struct DamageParty
{
    bool any = true;        ///< nothing written: every source or target
    bool anyPlayer = false; ///< `Player`
    bool you = false;       ///< `You`: the trigger's controller
    bool opponent = false;  ///< `Opponent` / `Player.Opponent`: a player other than the controller
    /// `Player.TriggeredDefendingPlayer`: the player the damage was dealt to as the defending player. Combat
    /// damage to a player can only be dealt to the player the source attacks, so the damaged player is that one.
    bool triggeredDefendingPlayer = false;
    /// `Player.attackedYouTheirLastTurn` / `Opponent.attackedYouTheirLastTurn`: the damaged player attacked the
    /// trigger's controller during that player's own last turn. The Opponent form additionally requires the damaged
    /// player not to be the controller.
    bool attackedYouTheirLastTurn = false;
    bool attackedYouTheirLastTurnOpponent = false;
    /// `Player.EnchantedBy`: the damaged player is the player the watcher (an Aura) enchants.
    bool enchantedBy = false;
    /// `Player.IsRemembered`: the damaged player is one the watcher or its Effect remembered.
    bool isRemembered = false;
    /// `Player.OriginalHostRemembered`: the damaged player is one the card that granted the trigger remembered.
    bool originalHostRemembered = false;
    /// `Player.withMoreLandsThanYou` / `Opponent.withMoreLandsThanYou`: the damaged player controls more lands
    /// than the trigger's controller.
    bool moreLandsThanYou = false;
    /// `Player.counters_<compare>_<type>` (counters_EQ0_Contract): a counter count comparison on the damaged
    /// player. One per alternative; a combined form with another property is not read.
    bool hasCounterCompare = false;
    ConditionCompare counterCompare;
    QString counterType;
    bool cards = false;    ///< at least one card alternative is written
    ValidSelector card;    ///< the card alternatives only, judged against the source or the damaged card
    bool selfOnly = false; ///< the card alternatives are exactly `Card.Self`

    /// True when a player target is accepted, judged against every fact the event supplied.
    [[nodiscard]] bool acceptsPlayer(const DamagePlayerFacts &facts) const;
    /// The original reading, for callers that know only these three facts.
    [[nodiscard]] bool
    acceptsPlayer(bool controlledByYou, bool isDefendingPlayer = false, bool attackedYouLastTurn = false) const;
};

/// The `Mode$ DamageDone` / `DamageDoneOnce` / `DamageDealtOnce` / `DamageAll` part of a `T:` line. Parsed by
/// TriggerSpec::parse; the server half (TRIG-S7b) consults it once damage is dealt. Shapes not parsed keep their
/// reasons and stay manual; the old `trigger:DamageDone` gate is gone.
struct DamageDoneSpec
{
    enum class Combat
    {
        Any,      ///< `CombatDamage$` absent
        Only,     ///< `CombatDamage$ True`
        NonCombat ///< `CombatDamage$ False`
    };

    bool once = false;      ///< Mode$ DamageDoneOnce: one trigger for all the damage one thing was dealt at once
    /// Mode$ ExcessDamage: the trigger watches the excess part of a hit (CR 120.4a); its offer's amount is the excess.
    bool excess = false;
    bool dealtOnce = false; ///< Mode$ DamageDealtOnce: one trigger for all the damage one source dealt at once
    /// Mode$ DamageAll: one trigger per simultaneous damage batch when one or more sources matching ValidSource$ dealt
    /// damage to one or more things matching ValidTarget$. The offer's amount is the total matching damage; its event
    /// record names the first matching damaged thing (TriggeredTarget$).
    bool all = false;
    DamageParty source; ///< `ValidSource$`
    DamageParty target; ///< `ValidTarget$`
    Combat combat = Combat::Any;
    /// `DamageAmount$` (or, on DamageDealtOnce, `AtLeastOneInstance$`) operator (EQ, NE, GE, GT, LE, LT); empty when
    /// absent. AtLeastOneInstance$ is judged per damage instance, which the per-event match already does before
    /// DamageDealtOnce folds the instances of one source into one offer.
    QString amountCompare;
    int amountOperand = 0; ///< `DamageAmount$` / `AtLeastOneInstance$` number
    /// `DamageAmount$` compares with the damaged card's toughness instead of a number (`EQTargetToughness`).
    bool amountTargetToughness = false;
    /// `TargetRelativeToSource$ Player.CardOwner`: the damaged thing must be the player who owns the damage source.
    bool targetIsSourceOwner = false;
    QString execute; ///< the `Execute$` SVar name

    /// Stable reasons (`trigger-valid:...`, `trigger-param:<Mode>.<Key>`, `trigger-zone:...`); empty when every
    /// parameter is understood. Does not include the `trigger:<Mode>` gate TriggerSpec adds.
    QStringList unsupported;

    /// True when @p amount passes `DamageAmount$` (or none was written). @p damagedTarget is the damaged card's
    /// facts, read only by the TargetToughness form; a player (no card) never passes it.
    [[nodiscard]] bool amountMatches(int amount, const CardFacts *damagedTarget = nullptr) const;

    /// True when `DamageAmount$` judges the offer's total rather than each hit (DamageDoneOnce): the server checks
    /// it once the batch is complete, so the per-event match leaves it alone.
    [[nodiscard]] bool amountJudgedOnTotal() const
    {
        return once;
    }

    static DamageDoneSpec parse(const ScriptAbility &trigger);
};

} // namespace rules

#endif
