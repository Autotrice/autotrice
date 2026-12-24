// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_FIXED_TOKENS_H
#define COCKATRICE_RULES_EFFECTS_FIXED_TOKENS_H

#include <QString>

namespace rules
{

/// A Forge API that always makes the same token (`Investigate` makes a Clue). Both halves of the family read this
/// one table, so a new fixed-token API is one row.
struct FixedTokenMaker
{
    const char *api;
    const char *tokenScript; ///< token script file base name in the operator's checkout
    const char *amountParam; ///< the integer parameter that says how many
};

/// The row for @p api, or nullptr when it is not a fixed token maker.
const FixedTokenMaker *fixedTokenMaker(const QString &api);

} // namespace rules

#endif
