#ifndef COCKATRICE_RULES_LAND_PLAY_STATIC_H
#define COCKATRICE_RULES_LAND_PLAY_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>
#include <optional>

namespace rules
{

/**
 * A continuous static that changes how many lands a player may play each turn:
 * `S:Mode$ Continuous | Affected$ You|Player|Opponent | AdjustLandPlays$ <N>|Unlimited`.
 *
 * A player's land plays per turn are 1 plus the sum of the statics that affect them, or unlimited when one says so.
 * `S:Mode$ CantPlayLand | Player$ You|Player|Opponent` (no Player$ means every player) forbids land plays instead and
 * wins over any extra plays. A `ValidCard$` (a set, a chosen name) or `Origin$` leaves it manual.
 * A condition (`IsPresent$`, `CheckSVar$`, ...) is carried: the server judges it from the board each time it counts
 * the plays. `EffectZone$ Command` marks a line that applies from the command zone (a conspiracy), not the battlefield.
 * Lines with a dynamic amount (an SVar name), an `Affected$` that is not a bare player word, or other continuous
 * effects stay unsupported and keep a specific reason.
 */
struct LandPlayStatic
{
    bool present = false;
    bool unlimited = false;
    bool forbids = false; ///< `Mode$ CantPlayLand | Player$ You|Player|Opponent`: the plays drop to none
    int extra = 0;        ///< additional plays; ignored when unlimited
    /// `EffectZone$ Command`: the static applies from the command zone (a conspiracy), not from the battlefield.
    bool commandZone = false;
    ValidSelector::PlayerTerm target;
    StaticCondition condition; ///< a gate (`IsPresent$`, `CheckSVar$`, ...): the static applies only while it holds
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Whether the static changes the plays of the player it is controlled by (@p isController) or of another one.
    /// @p moreLands: for a `withMoreLandsThanYou` Player$, whether that player controls more lands than the static's
    /// controller (unset: the board can't be read). An unreadable count never restricts.
    [[nodiscard]] bool affects(bool isController, std::optional<bool> moreLands = std::nullopt) const
    {
        return target.allows(isController) && target.moreLands(moreLands) == Match::Yes;
    }

    /// Lines without `AdjustLandPlays$` are not this static (present false).
    static LandPlayStatic parse(const ScriptAbility &ability);

private:
    static LandPlayStatic parseForbid(const ScriptAbility &ability);
};

} // namespace rules

#endif
