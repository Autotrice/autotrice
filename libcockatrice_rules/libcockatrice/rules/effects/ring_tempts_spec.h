// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RING_TEMPTS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RING_TEMPTS_SPEC_H

#include "../card_script.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of `RingTemptsYou` (and `Venture`) links, shared by venture.cpp and
/// ring_tempts_handler.cpp.
struct RingTemptsSpec
{
    QString defined;
    bool hasUndercity = false;
    QString undercity;

    static RingTemptsSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const RingTemptsSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RING_TEMPTS_SPEC_H
