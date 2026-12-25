// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONTROL_STATIC_H
#define COCKATRICE_RULES_CONTROL_STATIC_H

#include "control_spec.h"

namespace rules
{

/// CONT-GRANTS-3: whether the server runs this `S:Mode$ Continuous | GainControl$ ...` line: the controller of the
/// aura or equipment (`GainControl$ You`) takes the permanent it is attached to (`AffectedDefined$ Enchanted` or
/// `Equipped`), optionally narrowed by `Affected$`. Server_ControlStatics reads the same predicate.
inline bool controlStaticRuns(const ControlSpec &spec)
{
    return spec.api == ControlSpec::Api::Static && spec.reasons.isEmpty() &&
           (spec.newController == QLatin1String("You") || spec.newController == QLatin1String("Player.isMonarch")) &&
           (spec.affectedDefined == QLatin1String("Enchanted") || spec.affectedDefined == QLatin1String("Equipped"));
}

} // namespace rules

#endif
