// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Venture: the support side. The resolve side is game/effects/designation_handler.cpp in the network library.
//
// "Venture into the dungeon" takes no parameters beyond `Defined$`: You, or one player the server resolves from the
// ability's context (a chosen player or a trigger's player; several players stay manual). The dungeons themselves are
// token scripts (K:Dungeon lists the rooms); the server picks or advances the dungeon and puts the room's ability on
// the stack.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "effect_spec_cache.h"
#include "ring_tempts_spec.h"

namespace rules
{

RingTemptsSpec RingTemptsSpec::parse(const ScriptAbility &ability)
{
    RingTemptsSpec spec;
    spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
    spec.hasUndercity = ability.has(QStringLiteral("Undercity"));
    spec.undercity = ability.param(QStringLiteral("Undercity")).trimmed();
    return spec;
}

std::shared_ptr<const RingTemptsSpec> RingTemptsSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<RingTemptsSpec>(ability, RingTemptsSpec::parse);
}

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

/// The player forms that always name exactly one player once the trigger or the chain supplies it. Every other form
/// (every player, the opponents, "the players who ...", a negated remembered form) may name several, which
/// designation_handler refuses.
bool onePlayerForm(const QString &defined)
{
    if (defined == QLatin1String("ParentTarget")) {
        return true; // the lone parent's targeted player (definedresolver reads ctx.targetPlayer)
    }
    const PlayerSpec spec = PlayerSpec::parse(defined);
    switch (spec.kind) {
        case PlayerSpec::Kind::RememberedOwner:
        case PlayerSpec::Kind::RememberedController:
            return !spec.negated;
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::Promised:
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::TargetedController:
        case PlayerSpec::Kind::TargetedOwner:
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TargetedOrController:
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredActivator:
        case PlayerSpec::Kind::TriggeredCardController:
        case PlayerSpec::Kind::TriggeredCardOwner:
        case PlayerSpec::Kind::TriggeredAttackerOwner:
        case PlayerSpec::Kind::TriggeredTargetController:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::TriggeredAttackerController:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredSourceController:
        case PlayerSpec::Kind::TriggeredBlockerController:
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
        case PlayerSpec::Kind::EnchantedOwner:
        case PlayerSpec::Kind::EquippedController:
        case PlayerSpec::Kind::EquippedOwner:
        case PlayerSpec::Kind::SourceController:
        case PlayerSpec::Kind::CardOwner:
        case PlayerSpec::Kind::ActivePlayer:
        case PlayerSpec::Kind::NextPlayerToYourRight:
        case PlayerSpec::Kind::ChoosingPlayer:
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
    const std::shared_ptr<const RingTemptsSpec> spec = RingTemptsSpec::cached(ability);
    const QString &defined = spec->defined;
    if (!defined.isEmpty() && !singlePlayerForm(defined)) {
        reasons.append(QStringLiteral("defined:Venture.%1").arg(defined));
    }
    if (ability.api == QLatin1String("Venture") && spec->hasUndercity && spec->undercity != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Venture.Undercity"));
    }
    return reasons;
}

} // namespace

void registerVentureChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkVenture);
    // designation_handler needs exactly one player; a form that may name several keeps its reason.
    check.readsDefined = [](const ScriptAbility &, const QString &form) { return onePlayerForm(form); };
    check.definedNamesPlayers = true; // a damaged permanent is no venturing player
    registry.add(QStringLiteral("Venture"), check);

    // "The Ring tempts you" takes no parameters beyond `Defined$ You`, like Venture.
    EffectCheck ring;
    ring.check = listCheck(checkVenture);
    registry.add(QStringLiteral("RingTemptsYou"), ring);
}

} // namespace rules
