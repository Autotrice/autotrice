// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_HAND_SIZE_STATIC_H
#define COCKATRICE_RULES_HAND_SIZE_STATIC_H

#include "card_script.h"
#include "count_expr.h"
#include "static_condition.h"

#include <QMap>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * A continuous static that changes players' maximum hand size:
 * `S:Mode$ Continuous | Affected$ You|Player|Opponent | SetMaxHandSize$ Unlimited|<N>` or
 * `RaiseMaxHandSize$ <+/-N>`.
 *
 * A dynamic amount (`SetMaxHandSize$ X` with `SVar:X:Count$...`) is read when the face's svars
 * resolve it to a supported count expression; the server evaluates it with the static's own card as
 * the source. A `Condition$` / `IsPresent$` / `CheckSVar$` gate that
 * StaticCondition reads and can measure from the board is judged by the server each time the limit is read. Other
 * gates, amounts that need a target or the library, unsupported `Affected$` selectors, or extra continuous effects on
 * the same line remain unsupported and keep vetoing the card.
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
        Chosen, ///< `Player.Chosen`: the player the static's permanent chose as it entered
    };

    Kind kind = None;
    Target target = Nobody;
    int value = 0; ///< SetFixed: non-negative limit; Raise: signed delta
    /// SetFixed / Raise: the amount when the script gives a count expression (`SetMaxHandSize$ X`)
    /// instead of an integer. Evaluated by the server against a board with the static's card as source.
    std::optional<CountExpr> amount;
    StaticCondition condition; ///< the line's gate; `conditional` is false for a plain line
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }

    /// Parses a `Mode$ Continuous` static that carries `SetMaxHandSize$` or `RaiseMaxHandSize$`;
    /// returns `Kind::None` for any other static line. @p svars resolves a named amount (`X`).
    static HandSizeStatic parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

} // namespace rules

#endif
