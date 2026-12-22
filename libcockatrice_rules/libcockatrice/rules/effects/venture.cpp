// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Venture: the support side. The resolve side is game/effects/venture_handler.cpp in the network library.
//
// "Venture into the dungeon" takes no parameters beyond `Defined$`: You, or one player the server resolves from the
// ability's context (a chosen player or a trigger's player; several players stay manual). The dungeons themselves are
// token scripts (K:Dungeon lists the rooms); the server picks or advances the dungeon and puts the room's ability on
// the stack.

#include "../effect_registry.h"
#include "../player_spec.h"

namespace rules
{

namespace
{

/// True for `You` and the player forms that name exactly one player; the server still refuses when one resolves to
/// anything but a single player.
bool singlePlayerForm(const QString &defined)
{
    switch (PlayerSpec::parse(defined).kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredActivator:
        case PlayerSpec::Kind::TriggeredCardController:
        case PlayerSpec::Kind::TriggeredCardOwner:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::TriggeredAttackerController:
            return true;
        default:
            return false;
    }
}

QStringList checkVenture(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    QSet<QString> allowed = {QStringLiteral("Defined")};
    if (ability.api == QLatin1String("Venture")) {
        allowed.insert(QStringLiteral("Undercity"));
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (!defined.isEmpty() && !singlePlayerForm(defined)) {
        reasons.append(QStringLiteral("defined:Venture.%1").arg(defined));
    }
    if (ability.api == QLatin1String("Venture") && ability.has(QStringLiteral("Undercity")) &&
        ability.param(QStringLiteral("Undercity")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Venture.Undercity"));
    }
    return reasons;
}

} // namespace

void registerVentureChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkVenture(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkVenture;
    registry.add(QStringLiteral("Venture"), check);

    // RING-TEMPTS: "The Ring tempts you" takes no parameters beyond `Defined$ You`, like Venture.
    EffectCheck ring;
    ring.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkVenture(ability, playerChosen, nullptr);
    };
    ring.checkWithSvars = checkVenture;
    registry.add(QStringLiteral("RingTemptsYou"), ring);
}

} // namespace rules
