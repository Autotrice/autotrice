// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RestartGame (CR 727): the support side. The resolve side is game/effects/restart_game_handler.cpp in the network
// library.
//
// Only the one shape the server can run is accepted: the restrict params that name "the cards exiled with the source
// that are not Auras stay", and a SubAbility that is the matching return from exile. Anything else is refused with
// `param:RestartGame.<key>`.

#include "../check_context.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "restart_game_spec.h"

namespace rules
{

bool RestartGameSpec::isKeptReturn(const ScriptAbility &ability)
{
    const auto is = [&ability](const char *key, const char *value) {
        return ability.param(QLatin1String(key)).trimmed() == QLatin1String(value);
    };
    return ability.api == QLatin1String("ChangeZoneAll") && is("ChangeType", "Permanent.nonAura+ExiledWithSource") &&
           is("Origin", "Exile") && is("Destination", "Battlefield") && is("GainControl", "True") &&
           !ability.has(QStringLiteral("SubAbility"));
}

RestartGameSpec RestartGameSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    RestartGameSpec spec;
    spec.restrictFromZone = ability.param(QStringLiteral("RestrictFromZone")).trimmed();
    spec.restrictFromValid = ability.param(QStringLiteral("RestrictFromValid")).trimmed();
    spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
    spec.subAbilityIsKeptReturn = svars && !spec.subAbility.isEmpty() && svars->contains(spec.subAbility) &&
                                  isKeptReturn(ScriptAbility::parse(svars->value(spec.subAbility)));
    return spec;
}

std::shared_ptr<const RestartGameSpec> RestartGameSpec::cached(const ScriptAbility &ability,
                                                               const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<RestartGameSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return RestartGameSpec::parse(item, map);
        });
}

namespace
{

QStringList checkRestartGame(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Planeswalker",      "Ultimate",   "RestrictFromZone",
                                          "RestrictFromValid", "SubAbility", "SpellDescription"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const RestartGameSpec> spec = RestartGameSpec::cached(ability, svars);
    if (spec->restrictFromZone != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("param:RestartGame.RestrictFromZone"));
    }
    if (spec->restrictFromValid != QLatin1String("Card.!ExiledWithSource,Spell,Card.Aura")) {
        reasons.append(QStringLiteral("param:RestartGame.RestrictFromValid"));
    }
    if (!spec->subAbilityIsKeptReturn) {
        reasons.append(QStringLiteral("param:RestartGame.SubAbility"));
    }
    return reasons;
}

} // namespace

void registerRestartGameChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkRestartGame);
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("RestartGame"), check);
}

} // namespace rules
