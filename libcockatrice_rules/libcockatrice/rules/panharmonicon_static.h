#ifndef COCKATRICE_RULES_PANHARMONICON_STATIC_H
#define COCKATRICE_RULES_PANHARMONICON_STATIC_H

#include "card_script.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * `S:Mode$ Panharmonicon | ValidMode$ ChangesZone[,ChangesZoneAll] | ValidCard$ <watcher> | ValidCause$ <entering card> |
 * Destination$ Battlefield`: if a card entering the battlefield causes a triggered ability of a permanent matching
 * ValidCard$ to trigger, that ability triggers an additional time. Read: entering, dying, attacking, drawing, and the
 * no-ValidMode form (any trigger). Other ValidMode$ values, conditions, Secondary$ and other params veto the card.
 *
 * validCard is judged against the permanent whose ability triggers, validCause against the entering card; both from the
 * point of view of the static's controller.
 *
 * `S:Mode$ DisableTriggers` takes the same shape (ValidMode$ ChangesZone[,ChangesZoneAll] with Destination$ Battlefield
 * or Origin$ Battlefield + Destination$ Graveyard, optional ValidCard$, Secondary$ True) and drops the offer instead.
 */
struct PanharmoniconStatic
{
    /// Which triggers the static doubles (the trigger's event, and what ValidCause$ is judged against).
    enum class Mode
    {
        None,
        Entered, ///< ValidMode$ ChangesZone[All], Destination$ Battlefield: cause is the entering card
        Dying,   ///< ValidMode$ ChangesZone[All], Origin$ Battlefield, Destination$ Graveyard: cause is the dying card
        Attacks, ///< ValidMode$ Attacks[,AttackersDeclared...]: cause is the attacking creature (per-attacker triggers)
        Drawn,   ///< ValidMode$ Drawn: no cause
        Any      ///< no ValidMode$: every triggered ability of a ValidCard$ permanent
    };
    Mode mode = Mode::None;
    bool isPanharmonicon = false; ///< the line is a Mode$ Panharmonicon or DisableTriggers static (supported or not)
    /// Mode$ DisableTriggers: the inverse. A trigger the mode covers, whose watcher matches validCard and whose cause
    /// matches validCause, is not offered at all (and is not doubled either). Only the entering and dying forms.
    bool disable = false;
    /// ValidCard$ named `inZoneBattlefield`: a card that already left the battlefield does not count.
    bool watcherOnBattlefield = false;
    ValidSelector validCard;
    ValidSelector validCause;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return isPanharmonicon && reasons.isEmpty();
    }

    static PanharmoniconStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
