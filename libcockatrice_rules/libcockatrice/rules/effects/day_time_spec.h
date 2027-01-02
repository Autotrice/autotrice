// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DAY_TIME_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DAY_TIME_SPEC_H

#include "../card_script.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ DayTime` link (`Value$ Day|Night|Switch`), shared by checkSupport() and day_time_handler.cpp.
struct DayTimeSpec
{
    enum class Value
    {
        Invalid,
        Day,
        Night,
        Switch
    };

    Value value = Value::Invalid;
    QString rawValue; ///< retained for refusal messages when value == Invalid

    [[nodiscard]] bool isValidValue() const
    {
        return value != Value::Invalid;
    }

    static DayTimeSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const DayTimeSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DAY_TIME_SPEC_H
