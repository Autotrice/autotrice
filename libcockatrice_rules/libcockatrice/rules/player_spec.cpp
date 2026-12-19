#include "player_spec.h"

#include "repeat_each.h"

namespace rules
{

namespace
{
/// `Spawner>TriggeredX`: a reflexive trigger names the players of the trigger that spawned it. Its offer token
/// carries the spawner's record, so the ordinary Triggered* kind reads it; only player-valued kinds map.
bool parseSpawnerForm(const QString &form, PlayerSpec &spec)
{
    const QString prefix = QStringLiteral("Spawner>");
    if (!form.startsWith(prefix)) {
        return false;
    }
    const PlayerSpec inner = PlayerSpec::parse(form.mid(prefix.size()));
    switch (inner.kind) {
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredActivator:
        case PlayerSpec::Kind::TriggeredCardController:
        case PlayerSpec::Kind::TriggeredCardOwner:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::TriggeredAttackerController:
        case PlayerSpec::Kind::TriggeredBlockerController:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredSourceController:
            spec.kind = inner.kind;
            return true;
        default:
            return false;
    }
}

/// `Player.Opponent+withMoreLandsThanYou` / `Opponent.withMoreLandsThanYou`: a player base followed by the
/// more-lands property. The base is read by the ordinary parser, so every spelling of it works (`Player` is every
/// player, `Opponent` / `Player.Opponent` / `Player.Other` are the caster's opponents).
bool parseMoreLandsForm(const QString &form, PlayerSpec &spec)
{
    static const QString prop = QStringLiteral("withMoreLandsThanYou");
    if (!form.endsWith(prop)) {
        return false;
    }
    int sep = -1;
    for (int i = form.size() - prop.size() - 1; i >= 0; --i) {
        if (form[i] == QLatin1Char('+') || form[i] == QLatin1Char('.')) {
            sep = i;
            break;
        }
    }
    if (sep <= 0) {
        return false;
    }
    const PlayerSpec base = PlayerSpec::parse(form.left(sep));
    if (base.kind != PlayerSpec::Kind::Opponents && base.kind != PlayerSpec::Kind::Each) {
        return false;
    }
    spec.kind = PlayerSpec::Kind::MoreLandsThanYou;
    spec.opponentsOnly = base.kind == PlayerSpec::Kind::Opponents;
    return true;
}
} // namespace

PlayerSpec PlayerSpec::parse(const QString &value)
{
    PlayerSpec spec;
    spec.form = value.trimmed();
    const QString &f = spec.form;
    using K = Kind;
    if (parseSpawnerForm(f, spec)) {
    } else if (parseMoreLandsForm(f, spec)) {
    } else if (isRememberedPlayer(f)) {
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
    } else if (f == QLatin1String("ChosenPlayer") || f == QLatin1String("Player.Chosen")) {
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
    } else if (f == QLatin1String("EnchantedController") || f == QLatin1String("Player.EnchantedController")) {
        spec.kind = K::EnchantedController;
    } else if (f == QLatin1String("EnchantedOwner")) {
        spec.kind = K::EnchantedOwner;
    } else if (f == QLatin1String("EquippedController")) {
        spec.kind = K::EquippedController;
    } else if (f == QLatin1String("EquippedOwner")) {
        spec.kind = K::EquippedOwner;
    } else if (f == QLatin1String("Player.lifeEQX")) {
        spec.kind = K::HighestLife;
    } else if (f.startsWith(QLatin1String("Player.OpponentOf ")) || f.startsWith(QLatin1String("OpponentOf "))) {
        spec.kind = K::OpponentOf;
        spec.innerForm = f.mid(f.indexOf(QLatin1Char(' ')) + 1).trimmed();
    } else if (f == QLatin1String("Player.LostLifeThisTurn") || f == QLatin1String("LostLifeThisTurn")) {
        spec.kind = K::LostLifeThisTurn;
    }
    return spec;
}

bool PlayerSpec::usesTriggered() const
{
    if (kind == Kind::OpponentOf) {
        return PlayerSpec::parse(innerForm).usesTriggered();
    }
    return kind == Kind::TriggeredPlayer || kind == Kind::TriggeredActivator || kind == Kind::TriggeredCardController ||
           kind == Kind::TriggeredCardOwner || kind == Kind::TriggeredDefendingPlayer ||
           kind == Kind::TriggeredAttackerController || kind == Kind::TriggeredBlockerController ||
           kind == Kind::TriggeredTarget || kind == Kind::TriggeredSourceController;
}

} // namespace rules
