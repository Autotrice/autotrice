// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_BLOCK_COUNT_GRANT_H
#define COCKATRICE_RULES_BLOCK_COUNT_GRANT_H

#include "card_script.h"
#include "count_expr.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QStringList>

namespace rules
{

/**
 * What one `S:Mode$ Continuous | CanBlockAmount$ N` (or `CanBlockAny$ True`) line grants: the affected creatures
 * can block N additional creatures, or any number. N may be an SVar count (`CanBlockAmount$ X`, evaluated against
 * the board when blockers are declared). The selector and the gate are read like KeywordGrant's; AddKeyword$ /
 * AddPower$ / AddToughness$ on the same line belong to their own readers.
 */
struct BlockCountGrant
{
    bool present = false; ///< a Continuous static with CanBlockAmount$ or CanBlockAny$
    int extra = 0;        ///< additional creatures the affected creature can block
    CountExpr extraExpr;  ///< `CanBlockAmount$ X` instead of a fixed number; unsupported when unset
    bool any = false;     ///< it can block any number of creatures
    ValidSelector affected;
    StaticCondition condition;
    QStringList unsupported;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() && (any || extra > 0 || extraExpr.isSupported());
    }

    /// The additional creatures the affected creature can block now: the fixed number, or the count evaluated
    /// against @p board (0 when it can't be read).
    [[nodiscard]] int amount(const BoardView &board) const;

    static BlockCountGrant parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

} // namespace rules

#endif
