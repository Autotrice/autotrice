#include "player_spec.h"

#include "repeat_each.h"

namespace rules
{

PlayerSpec PlayerSpec::parse(const QString &value)
{
    PlayerSpec spec;
    spec.form = value.trimmed();
    const QString &f = spec.form;
    using K = Kind;
    if (isRememberedPlayer(f)) {
        spec.kind = K::RememberedPlayer;
        spec.rememberedId = rememberedPlayerId(f);
    } else if (f == QLatin1String("Remembered")) {
        spec.kind = K::RememberedPlayers;
    } else if (f == QLatin1String("You")) {
        spec.kind = K::You;
    } else if (f == QLatin1String("Player")) {
        spec.kind = K::Each;
    } else if (f == QLatin1String("Opponent") || f == QLatin1String("Player.Opponent") ||
               f == QLatin1String("Player.Other")) {
        spec.kind = K::Opponents;
    } else if (f == QLatin1String("ChosenPlayer")) {
        spec.kind = K::ChosenPlayer;
    } else if (f == QLatin1String("Promised")) {
        spec.kind = K::Promised;
    } else if (f == QLatin1String("TargetedController")) {
        spec.kind = K::TargetedController;
    } else if (f == QLatin1String("TargetedOwner")) {
        spec.kind = K::TargetedOwner;
    } else if (f == QLatin1String("Targeted") || f == QLatin1String("TargetedPlayer") ||
               f == QLatin1String("ThisTargetedPlayer")) {
        spec.kind = K::TargetedPlayer;
    } else if (f == QLatin1String("TargetedAndYou")) {
        spec.kind = K::TargetedAndYou;
    } else if (f == QLatin1String(".Chosen,You")) {
        spec.kind = K::ChosenAndYou;
    } else if (f == QLatin1String("TargetedOrController")) {
        spec.kind = K::TargetedOrController;
    } else if (f == QLatin1String("RememberedOwner")) {
        spec.kind = K::RememberedOwner;
    } else if (f == QLatin1String("RememberedController")) {
        spec.kind = K::RememberedController;
    } else if (f == QLatin1String("TriggeredPlayer")) {
        spec.kind = K::TriggeredPlayer;
    } else if (f == QLatin1String("TriggeredActivator")) {
        spec.kind = K::TriggeredActivator;
    } else if (f == QLatin1String("TriggeredCardController")) {
        spec.kind = K::TriggeredCardController;
    } else if (f == QLatin1String("TriggeredCardOwner")) {
        spec.kind = K::TriggeredCardOwner;
    } else if (f == QLatin1String("TriggeredDefendingPlayer") || f == QLatin1String("TriggeredAttackedTarget")) {
        // TriggeredAttackedTarget names the attacked player, or the controller of the attacked planeswalker.
        spec.kind = K::TriggeredDefendingPlayer;
    } else if (f == QLatin1String("TriggeredAttackerController") || f == QLatin1String("TriggeredAttackingPlayer")) {
        spec.kind = K::TriggeredAttackerController;
    } else if (f == QLatin1String("TriggeredBlockerController")) {
        spec.kind = K::TriggeredBlockerController;
    } else if (f == QLatin1String("TriggeredTarget")) {
        spec.kind = K::TriggeredTarget;
    } else if (f == QLatin1String("TriggeredSourceController")) {
        spec.kind = K::TriggeredSourceController;
    } else if (f == QLatin1String("OppNonTriggeredTarget")) {
        spec.kind = K::OppNonTriggeredTarget;
    } else if (f == QLatin1String("EnchantedPlayer") || f == QLatin1String("Player.EnchantedBy")) {
        spec.kind = K::EnchantedPlayer;
    } else if (f == QLatin1String("EnchantedController")) {
        spec.kind = K::EnchantedController;
    } else if (f == QLatin1String("EnchantedOwner")) {
        spec.kind = K::EnchantedOwner;
    } else if (f == QLatin1String("EquippedController")) {
        spec.kind = K::EquippedController;
    } else if (f == QLatin1String("EquippedOwner")) {
        spec.kind = K::EquippedOwner;
    } else if (f == QLatin1String("Player.lifeEQX")) {
        spec.kind = K::HighestLife;
    }
    return spec;
}

bool PlayerSpec::usesTriggered() const
{
    return kind == Kind::TriggeredPlayer || kind == Kind::TriggeredActivator || kind == Kind::TriggeredCardController ||
           kind == Kind::TriggeredCardOwner || kind == Kind::TriggeredDefendingPlayer ||
           kind == Kind::TriggeredAttackerController || kind == Kind::TriggeredBlockerController ||
           kind == Kind::TriggeredTarget || kind == Kind::TriggeredSourceController;
}

} // namespace rules
