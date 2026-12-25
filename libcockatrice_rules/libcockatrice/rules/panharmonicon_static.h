// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PANHARMONICON_STATIC_H
#define COCKATRICE_RULES_PANHARMONICON_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * `S:Mode$ Panharmonicon | ValidMode$ <modes> | ValidCard$ <watcher> | ValidCause$ <cause> | ...`: if an event of one
 * of the ValidMode$ kinds causes a triggered ability of a permanent matching ValidCard$ to trigger, that ability
 * triggers an additional time (Forge's StaticAbilityPanharmonicon).
 *
 * ValidCard$ is judged against the permanent whose ability triggers (the watcher). What ValidCause$ is judged against
 * depends on the mode: the card(s) that moved for ChangesZone/ChangesZoneAll, the attacker(s) for Attacks/
 * AttackersDeclared, the spell for SpellCast/SpellCopy, the card the event is about for Discarded/Sacrificed/counters/
 * TurnFaceUp, the targeted permanent or player for BecomesTarget, the damage's source for DamageDone/DamageDoneOnce/
 * DamageDealtOnce/DamageAll. LifeGained judges ValidPlayer$ against the player who gained life. No ValidMode$ covers
 * every trigger of the ValidCard$ permanent.
 *
 * The extra filters a mode reads are kept apart: ValidSource$ and ValidTarget$ (with CombatDamage$ True) judge the
 * damage event's source and damaged thing, ValidTarget$ judges what a BecomesTarget event targeted, ValidTurned$
 * judges the card TurnFaceUp turned, and ValidZone$ limits the zone the watcher may sit in (Battlefield when absent).
 * A DisableTriggers line may instead name the trigger kind it silences with ValidTrigger$ (Triggered.Ward).
 *
 * `S:Mode$ DisableTriggers` takes the same shape but drops the offer instead. Only the zone-change forms are
 * suppressed by the server (entering: Destination$ Battlefield; dying: Origin$ Battlefield + Destination$ Graveyard,
 * optional ValidCard$, Secondary$ True).
 *
 * `Condition$` / `IsPresent$` / `CheckSVar$` on the line is a gate the server measures before it applies the static.
 */
struct PanharmoniconStatic
{
    /// What the static's `ValidCause$` (or `ValidPlayer$`) is judged against.
    enum class Cause
    {
        None,     ///< no cause card: a Drawn trigger, or a static with no ValidMode$ at all
        Moved,    ///< ChangesZone / ChangesZoneAll: the card(s) that changed zones (a batch for ...All)
        Attacker, ///< Attacks / AttackersDeclared / AttackersDeclaredOneTarget: the attacking creature(s)
        Spell,    ///< SpellCast / SpellCastOrCopy: the spell that was cast
        Subject,  ///< Discarded(All) / Sacrificed / counters / TurnFaceUp: the card the event is about
        Player,   ///< LifeGained: `ValidPlayer$` on the player whose life total went up
        Damage,   ///< DamageDone(Once) / DamageDealtOnce / DamageAll: the damage's source
        Target,   ///< BecomesTarget(Once): the permanent or player that became the target
        Room      ///< RoomEntered: a dungeon's room ability (ValidCard$ judges the dungeon, ValidZone$ Command)
    };
    Cause cause = Cause::None;
    /// `ValidMode$` names the static covers, as written; empty covers every triggered ability.
    QStringList modes;
    /// ChangesZone / ChangesZoneAll: `Origin$` and `Destination$` as server zone names ("table", "grave", ...);
    /// empty means any.
    QStringList originZones;
    QStringList destinationZones;
    /// `ValidZone$` as server zone names ("table", "stack", "command", ...): the zone(s) the watcher may sit in.
    /// Empty means the battlefield (and permanents that just left it), which is what the offer path watches.
    QStringList validZones;
    bool isPanharmonicon = false; ///< the line is a Mode$ Panharmonicon or DisableTriggers static (supported or not)
    /// Mode$ DisableTriggers: the inverse. A trigger the mode covers, whose watcher matches validCard and whose cause
    /// matches validCause, is not offered at all (and is not doubled either).
    bool disable = false;
    /// ValidCard$ named `inZoneBattlefield`: a card that already left the battlefield does not count.
    bool watcherOnBattlefield = false;
    ValidSelector validCard;
    /// ValidCard$ `<selector>.IsRemembered` (taken out of validCard): the watcher must be a card the hosting Effect
    /// remembers. Only an Effect's static can answer it; a permanent's own line with it covers nothing.
    bool watcherRemembered = false;
    ValidSelector validCause;
    /// LifeGained: `ValidPlayer$` (whose life gain counts); None when absent.
    ValidSelector::PlayerWord validPlayer = ValidSelector::PlayerWord::None;
    /// SpellCast: `ValidActivator$` (who must have cast it); None when absent.
    ValidSelector::PlayerWord validActivator = ValidSelector::PlayerWord::None;
    /// Damage modes: `ValidSource$` (the damage's source) and `ValidTarget$` (the damaged thing); BecomesTarget:
    /// `ValidTarget$` (the thing that became the target).
    ValidSelector validSource;
    ValidSelector validTarget;
    /// TurnFaceUp: `ValidTurned$` (the card turned face up).
    ValidSelector validTurned;
    /// Damage modes: `CombatDamage$ True` (only combat damage counts).
    bool combatDamageOnly = false;
    /// DisableTriggers: `ValidTrigger$` trigger kinds it silences (only "Triggered.Ward" is read).
    QStringList validTrigger;
    /// `Condition$` / `IsPresent$` / `CheckSVar$`: measured by the server when it offers.
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return isPanharmonicon && reasons.isEmpty();
    }

    static PanharmoniconStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
