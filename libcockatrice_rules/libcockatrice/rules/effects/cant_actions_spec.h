// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CANT_ACTIONS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CANT_ACTIONS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the cant-actions static keys read by `server_cant_actions.cpp`.
struct CantActionsSpec
{
    bool cantCopy = false;
    QString validCard;

    static CantActionsSpec parse(const ScriptAbility &ability)
    {
        CantActionsSpec spec;
        spec.cantCopy = ability.param(QStringLiteral("CantCopy")).trimmed() == QLatin1String("True");
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CantActionsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CantActionsSpec>(ability, &CantActionsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CANT_ACTIONS_SPEC_H
