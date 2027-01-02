// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DELAYED_TRIGGER_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DELAYED_TRIGGER_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the delayed-trigger link keys read by `delayed_trigger_handler.cpp`.
struct DelayedTriggerLineSpec
{
    QString validPlayer;

    static DelayedTriggerLineSpec parse(const ScriptAbility &ability)
    {
        DelayedTriggerLineSpec spec;
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const DelayedTriggerLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DelayedTriggerLineSpec>(ability, &DelayedTriggerLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DELAYED_TRIGGER_LINE_SPEC_H
