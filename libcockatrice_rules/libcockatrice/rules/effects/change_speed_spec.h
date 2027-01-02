// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CHANGE_SPEED_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CHANGE_SPEED_SPEC_H

#include "../card_script.h"
#include "../player_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `ChangeSpeed` link, shared by checkChangeSpeed() in effect_registry.cpp and
/// change_speed_handler.cpp.
struct ChangeSpeedSpec
{
    enum class Mode
    {
        Invalid,
        Increase,
        Decrease,
    };

    QString modeRaw;
    Mode mode = Mode::Invalid;

    QString defined; ///< trimmed `Defined$`, defaulting to "You" when absent
    PlayerSpec definedPlayer;

    [[nodiscard]] bool isValidMode() const
    {
        return mode != Mode::Invalid;
    }

    static ChangeSpeedSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const ChangeSpeedSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CHANGE_SPEED_SPEC_H
