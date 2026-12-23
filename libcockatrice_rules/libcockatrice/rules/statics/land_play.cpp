// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../land_play_static.h"

namespace rules
{
namespace statics
{

/// AdjustLandPlays$ on a continuous static. Supported lines are read by the server (maxLandPlays); the rest fall
/// through to checkContinuous, which names what is in the way.
bool checkLandPlays(const CardFace &, const ScriptAbility &ability, QStringList &)
{
    return LandPlayStatic::parse(ability).isSupported();
}

} // namespace statics
} // namespace rules
