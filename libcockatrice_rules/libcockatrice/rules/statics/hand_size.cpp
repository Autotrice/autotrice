// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../hand_size_static.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// SetMaxHandSize$ / RaiseMaxHandSize$.
bool checkHandSize(const CardFace &face, const ScriptAbility &ability, QStringList &)
{
    // Hand-size continuous statics (SetMaxHandSize$ / RaiseMaxHandSize$): applied during cleanup.
    if (HandSizeStatic::parse(ability, face.svars).isSupported()) {
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
