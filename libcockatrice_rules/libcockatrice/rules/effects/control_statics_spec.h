// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CONTROL_STATICS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CONTROL_STATICS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed presence gate for `GainControl$` static lines scanned by `server_control_statics.cpp`.
struct ControlStaticsSpec
{
    bool hasGainControl = false;
    QString gainControl;

    static ControlStaticsSpec parse(const ScriptAbility &ability)
    {
        ControlStaticsSpec spec;
        spec.hasGainControl = ability.has(QStringLiteral("GainControl"));
        spec.gainControl = ability.param(QStringLiteral("GainControl")).trimmed();
        return spec;
    }

    static std::shared_ptr<const ControlStaticsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ControlStaticsSpec>(ability, &ControlStaticsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CONTROL_STATICS_SPEC_H
