// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_DAMAGE_DONE_H
#define COCKATRICE_RULES_TRIGGER_DAMAGE_DONE_H

#include "../card_script.h"
#include "../valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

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
    bool cards = false;    ///< at least one card alternative is written
    ValidSelector card;    ///< the card alternatives only, judged against the source or the damaged card
    bool selfOnly = false; ///< the card alternatives are exactly `Card.Self`

    /// True when a player target is accepted. @p controlledByYou: the damaged player is the trigger's controller.
    /// @p isDefendingPlayer: the damaged player is the defending player (combat damage dealt to a player).
    /// @p attackedYouLastTurn: the damaged player attacked the controller during their own last turn.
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
    bool dealtOnce = false; ///< Mode$ DamageDealtOnce: one trigger for all the damage one source dealt at once
    /// Mode$ DamageAll: one trigger per simultaneous damage batch when one or more sources matching ValidSource$ dealt
    /// damage to one or more things matching ValidTarget$. The offer's amount is the total matching damage; its event
    /// record names the first matching damaged thing (TriggeredTarget$).
    bool all = false;
    DamageParty source; ///< `ValidSource$`
    DamageParty target; ///< `ValidTarget$`
    Combat combat = Combat::Any;
    QString amountCompare; ///< `DamageAmount$` operator (EQ, NE, GE, GT, LE, LT); empty when absent
    int amountOperand = 0; ///< `DamageAmount$` number
    /// `DamageAmount$` compares with the damaged card's toughness instead of a number (`EQTargetToughness`).
    bool amountTargetToughness = false;
    bool optional = false; ///< `OptionalDecider$ You`
    QString execute;       ///< the `Execute$` SVar name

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
