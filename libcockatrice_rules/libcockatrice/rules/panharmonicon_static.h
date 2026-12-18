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
 * AttackersDeclared, the spell for SpellCast, the card the event is about for Discarded/Sacrificed/counters/TurnFaceUp.
 * LifeGained judges ValidPlayer$ against the player who gained life. No ValidMode$ covers every trigger of the
 * ValidCard$ permanent.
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
        Player    ///< LifeGained: `ValidPlayer$` on the player whose life total went up
    };
    Cause cause = Cause::None;
    /// `ValidMode$` names the static covers, as written; empty covers every triggered ability.
    QStringList modes;
    /// ChangesZone / ChangesZoneAll: `Origin$` and `Destination$` as server zone names ("table", "grave", ...);
    /// empty means any.
    QStringList originZones;
    QStringList destinationZones;
    bool isPanharmonicon = false; ///< the line is a Mode$ Panharmonicon or DisableTriggers static (supported or not)
    /// Mode$ DisableTriggers: the inverse. A trigger the mode covers, whose watcher matches validCard and whose cause
    /// matches validCause, is not offered at all (and is not doubled either).
    bool disable = false;
    /// ValidCard$ named `inZoneBattlefield`: a card that already left the battlefield does not count.
    bool watcherOnBattlefield = false;
    ValidSelector validCard;
    ValidSelector validCause;
    /// LifeGained: `ValidPlayer$` (whose life gain counts); None when absent.
    ValidSelector::PlayerWord validPlayer = ValidSelector::PlayerWord::None;
    /// SpellCast: `ValidActivator$` (who must have cast it); None when absent.
    ValidSelector::PlayerWord validActivator = ValidSelector::PlayerWord::None;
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
