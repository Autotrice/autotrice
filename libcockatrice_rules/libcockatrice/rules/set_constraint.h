// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SET_CONSTRAINT_H
#define COCKATRICE_RULES_SET_CONSTRAINT_H

#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * What the cards of one multi-pick must satisfy together ("with different powers", "with total power 4 or less").
 * The ChooseCard, ChangeZone and Dig pickers all check their picks here.
 */
struct SetConstraint
{
    bool differentPowers = false;
    bool differentCmcs = false;
    bool shareLandType = false;
    bool onePerColorPair = false;     ///< every card is exactly two colors, and no two cards the same two
    std::optional<int> maxTotalPower; ///< the powers add up to no more than this
    int minTotalCardTypes = 0;        ///< a non-empty pick has at least this many card types among it
    /// One card per entry, matched by name (`SameNameAsEach$`): a name listed twice may be taken twice.
    std::optional<QStringList> namesFrom;

    /// Why @p chosen breaks the constraint, or an empty string. A fact that can't be read is a violation.
    [[nodiscard]] QString violation(const QList<CardFacts> &chosen) const;
};

} // namespace rules

#endif
