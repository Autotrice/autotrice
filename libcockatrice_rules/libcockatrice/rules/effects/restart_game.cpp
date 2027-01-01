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

#include <libcockatrice/rules/link_specs/restart_game_link_spec.h>

namespace rules
{

namespace
{

/// The return that follows the restart: every non-Aura permanent exiled with the source, onto the battlefield under
/// the activator's control.
bool isKeptReturn(const ScriptAbility &link)
{
    const rules::RestartGameLinkSpec linkSpec{link};
    const auto is = [&link](const char *key, const char *value) {
        return rules::RestartGameLinkSpec(link).named(QLatin1String(key)).trimmed() == QLatin1String(value);
    };
    return link.api == QLatin1String("ChangeZoneAll") && is("ChangeType", "Permanent.nonAura+ExiledWithSource") &&
           is("Origin", "Exile") && is("Destination", "Battlefield") && is("GainControl", "True") &&
           !linkSpec.hasSubAbility();
}

QStringList checkRestartGame(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Planeswalker",      "Ultimate",   "RestrictFromZone",
                                          "RestrictFromValid", "SubAbility", "SpellDescription"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.param(QStringLiteral("RestrictFromZone")).trimmed() != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("param:RestartGame.RestrictFromZone"));
    }
    if (ability.param(QStringLiteral("RestrictFromValid")).trimmed() !=
        QLatin1String("Card.!ExiledWithSource,Spell,Card.Aura")) {
        reasons.append(QStringLiteral("param:RestartGame.RestrictFromValid"));
    }
    const QString sub = ability.param(QStringLiteral("SubAbility")).trimmed();
    if (!svars || sub.isEmpty() || !svars->contains(sub) || !isKeptReturn(ScriptAbility::parse(svars->value(sub)))) {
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
