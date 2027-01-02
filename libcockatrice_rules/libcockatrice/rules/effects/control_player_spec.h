// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CONTROL_PLAYER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CONTROL_PLAYER_SPEC_H

#include "../card_script.h"
#include "../control_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `ControlPlayer` link, shared by checkControlPlayer() in gain_control.cpp and
/// control_player_handler.cpp.
struct ControlPlayerSpec
{
    ControlSpec control;
    bool hasDefined = false;
    QString definedRaw;
    bool hasController = false;
    QString controllerRaw;
    bool combatOnly = false;

    static ControlPlayerSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const ControlPlayerSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CONTROL_PLAYER_SPEC_H
