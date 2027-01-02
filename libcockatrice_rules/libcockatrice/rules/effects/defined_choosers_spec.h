// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DEFINED_CHOOSERS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DEFINED_CHOOSERS_SPEC_H

#include "../card_script.h"
#include "../player_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed chooser/target player fields used by `defined_choosers.h`.
struct DefinedChoosersSpec
{
    QString chooser;
    QString definedPlayer;
    bool hasValidTgts = false;
    PlayerSpec chooserPlayer;

    static DefinedChoosersSpec parse(const ScriptAbility &ability)
    {
        DefinedChoosersSpec spec;
        spec.chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        if (!spec.chooser.isEmpty()) {
            spec.chooserPlayer = PlayerSpec::parse(spec.chooser == QLatin1String("DefendingPlayer")
                                                       ? QStringLiteral("TriggeredDefendingPlayer")
                                                       : spec.chooser);
        }
        return spec;
    }

    static std::shared_ptr<const DefinedChoosersSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DefinedChoosersSpec>(ability, &DefinedChoosersSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DEFINED_CHOOSERS_SPEC_H
