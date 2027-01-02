// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CAST_RESTRICTIONS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CAST_RESTRICTIONS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the cast/activation restriction line keys read by `server_cast_restrictions.cpp`.
struct CastRestrictionsSpec
{
    QString costRaw;
    bool opponentTurn = false;
    bool playerTurn = false;
    bool powerUp = false;

    static CastRestrictionsSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) {
            return value.trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        };
        CastRestrictionsSpec spec;
        spec.costRaw = ability.param(QStringLiteral("Cost"));
        spec.opponentTurn = saysTrue(ability.param(QStringLiteral("OpponentTurn")));
        spec.playerTurn = saysTrue(ability.param(QStringLiteral("PlayerTurn")));
        spec.powerUp = saysTrue(ability.param(QStringLiteral("PowerUp")));
        return spec;
    }

    static std::shared_ptr<const CastRestrictionsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CastRestrictionsSpec>(ability, &CastRestrictionsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CAST_RESTRICTIONS_SPEC_H
