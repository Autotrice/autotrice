// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_HAND_SIZE_STATIC_H
#define COCKATRICE_RULES_HAND_SIZE_STATIC_H

#include "card_script.h"

#include <QStringList>

namespace rules
{

/**
 * A continuous static that changes players' maximum hand size:
 * `S:Mode$ Continuous | Affected$ You|Player|Opponent | SetMaxHandSize$ Unlimited|<N>` or
 * `RaiseMaxHandSize$ <+/-N>`.
 *
 * Lines with conditions (`Condition$`, `IsPresent$`, `CheckSVar$`), dynamic amounts (`X`, `Y`),
 * unsupported `Affected$` selectors (`Player.Chosen`), or extra continuous effects on the same line
 * remain unsupported and keep vetoing the card.
 */
struct HandSizeStatic
{
    enum Kind
    {
        None,
        SetUnlimited,
        SetFixed,
        Raise,
    };

    enum Target
    {
        Nobody,
        You,
        Player,
        Opponent,
    };

    Kind kind = None;
    Target target = Nobody;
    int value = 0; ///< SetFixed: non-negative limit; Raise: signed delta
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }

    /// Parses a `Mode$ Continuous` static that carries `SetMaxHandSize$` or `RaiseMaxHandSize$`;
    /// returns `Kind::None` for any other static line.
    static HandSizeStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
