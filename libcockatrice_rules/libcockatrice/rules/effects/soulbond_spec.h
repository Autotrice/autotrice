// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_SOULBOND_SPEC_H
#define COCKATRICE_RULES_EFFECTS_SOULBOND_SPEC_H

#include "../card_script.h"

#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Soulbond` link (`Pair$ Pick|Entering`), shared by checkSupport() and soulbond_handler.cpp.
struct SoulbondSpec
{
    enum class Pair
    {
        Invalid,
        Pick,
        Entering
    };

    Pair pair = Pair::Invalid;

    [[nodiscard]] bool isValidPair() const
    {
        return pair != Pair::Invalid;
    }

    static SoulbondSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const SoulbondSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_SOULBOND_SPEC_H
