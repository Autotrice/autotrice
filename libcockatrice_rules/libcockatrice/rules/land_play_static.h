#ifndef COCKATRICE_RULES_LAND_PLAY_STATIC_H
#define COCKATRICE_RULES_LAND_PLAY_STATIC_H

#include "card_script.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * A continuous static that changes how many lands a player may play each turn:
 * `S:Mode$ Continuous | Affected$ You|Player|Opponent | AdjustLandPlays$ <N>|Unlimited`.
 *
 * A player's land plays per turn are 1 plus the sum of the statics that affect them, or unlimited when one says so.
 * `S:Mode$ CantPlayLand | Player$ You|Player|Opponent` (no Player$ means every player) forbids land plays instead and
 * wins over any extra plays. A `ValidCard$` (a set, a chosen name), `Origin$`, or condition leaves it manual.
 * Lines with a condition, a dynamic amount (an SVar name), an `Affected$` that is not a bare player word, or other
 * continuous effects stay unsupported and keep a specific reason.
 */
struct LandPlayStatic
{
    bool present = false;
    bool unlimited = false;
    bool forbids = false; ///< `Mode$ CantPlayLand | Player$ You|Player|Opponent`: the plays drop to none
    int extra = 0;        ///< additional plays; ignored when unlimited
    ValidSelector::PlayerWord target = ValidSelector::PlayerWord::None;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Whether the static changes the plays of the player it is controlled by (@p isController) or of another one.
    [[nodiscard]] bool affects(bool isController) const
    {
        using W = ValidSelector::PlayerWord;
        return target == W::Player || (target == W::You && isController) || (target == W::Opponent && !isController);
    }

    /// Lines without `AdjustLandPlays$` are not this static (present false).
    static LandPlayStatic parse(const ScriptAbility &ability);

private:
    static LandPlayStatic parseForbid(const ScriptAbility &ability);
};

} // namespace rules

#endif
