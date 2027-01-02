// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TRIGGER_OFFERS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TRIGGER_OFFERS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the trigger-offer line keys read by `server_trigger_offers.cpp`.
struct TriggerOffersSpec
{
    QString description;
    QString executeRaw;
    QString execute;
    QString triggerDescription;

    static TriggerOffersSpec parse(const ScriptAbility &ability)
    {
        TriggerOffersSpec spec;
        spec.description = ability.param(QStringLiteral("Description")).trimmed();
        spec.executeRaw = ability.param(QStringLiteral("Execute"));
        spec.execute = spec.executeRaw.trimmed();
        spec.triggerDescription = ability.param(QStringLiteral("TriggerDescription")).trimmed();
        return spec;
    }

    static std::shared_ptr<const TriggerOffersSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<TriggerOffersSpec>(ability, &TriggerOffersSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TRIGGER_OFFERS_SPEC_H
