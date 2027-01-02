// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHAIN_READS_H
#define COCKATRICE_RULES_CHAIN_READS_H

#include "check_context.h"
#include "count_expr.h"

namespace rules::detail
{

/// Whether the offered trigger (or the game itself) supplies the player the `Defined$` form @p who names.
bool definedPlayerSupported(const QString &who, const TriggerScope &scope);
/// The player forms read from a target: this link's own or an earlier link's.
bool chainTargetPlayerSupported(const ScriptAbility &ability, const QString &who, bool hasTarget);
/// Every trigger value @p expr reads is one the trigger's event fills.
bool triggerValuesAvailable(const CountExpr &expr, const TriggerScope &scope);
/// Dig and DigUntil: answers `dig:player` and the `Defined$` reason upfront when the trigger or a target supplies
/// the player.
bool libraryPlayerAnswers(const CheckContext &context, const RefusalReason &reason);

} // namespace rules::detail

#endif
