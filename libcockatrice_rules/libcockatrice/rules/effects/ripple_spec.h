// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RIPPLE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RIPPLE_SPEC_H

#include "../card_script.h"

#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Ripple` link (`Amount$ N`), shared by checkSupport() and ripple_handler.cpp.
struct RippleSpec
{
    int amount = 0;
    bool validAmount = false;

    static RippleSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const RippleSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RIPPLE_SPEC_H
