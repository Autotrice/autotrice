// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TIME_TRAVEL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TIME_TRAVEL_SPEC_H

#include "../card_script.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ TimeTravel` link, shared by checkSupport() and time_travel_handler.cpp.
struct TimeTravelSpec
{
    static constexpr int kMaxPasses = 10;

    bool hasAmount = false;
    QString amountRaw; ///< retained for refusal messages when !validAmount
    int passes = 1;
    bool validAmount = true;
    bool hasValidTgts = false;

    static TimeTravelSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const TimeTravelSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TIME_TRAVEL_SPEC_H
