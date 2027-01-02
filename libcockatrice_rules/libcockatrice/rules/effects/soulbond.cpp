// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Soulbond (CR 702.95): the support side. The resolve side is game/effects/soulbond_handler.cpp in the network
// library. CardScript::parse writes `K:Soulbond` as two triggers running `DB$ Soulbond`: `Pair$ Pick` when this
// creature enters (its controller picks an unpaired creature they control) and `Pair$ Entering` when another creature
// they control enters (the entering creature is the partner). Both creatures must be unpaired creatures under the
// same player's control when the trigger resolves. Only the two forms above are known.

#include "../check_context.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "soulbond_spec.h"

#include <QSet>

namespace rules
{

SoulbondSpec SoulbondSpec::parse(const ScriptAbility &ability)
{
    SoulbondSpec spec;
    const QString pair = ability.param(QStringLiteral("Pair")).trimmed();
    if (pair == QLatin1String("Pick")) {
        spec.pair = Pair::Pick;
    } else if (pair == QLatin1String("Entering")) {
        spec.pair = Pair::Entering;
    }
    return spec;
}

std::shared_ptr<const SoulbondSpec> SoulbondSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<SoulbondSpec>(link, &SoulbondSpec::parse);
}

namespace
{

QStringList checkSoulbond(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Pair"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const SoulbondSpec> spec = SoulbondSpec::cached(ability);
    if (!spec->isValidPair()) {
        reasons.append(QStringLiteral("param:Soulbond.Pair"));
    }
    return reasons;
}

} // namespace

void registerSoulbondChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkSoulbond);
    check.changesBoard = true;
    registry.add(QStringLiteral("Soulbond"), check);
}

} // namespace rules
