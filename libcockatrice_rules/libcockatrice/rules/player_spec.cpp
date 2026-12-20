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

/// The player base a `Player.<property>` form starts with, or Unsupported for any other word.
PlayerSpec::Kind baseKind(const QString &word)
{
    using K = PlayerSpec::Kind;
    if (word == QLatin1String("Player")) {
        return K::Each;
    }
    if (word == QLatin1String("You") || word == QLatin1String("Player.You")) {
        return K::You;
    }
    if (word == QLatin1String("Opponent") || word == QLatin1String("Player.Opponent") ||
        word == QLatin1String("Player.Other")) {
        return K::Opponents;
    }
    return K::Unsupported;
}

/// One property after a player base (`Player.Chosen`, `Opponent.IsCorrupted`, `Player.controlsCreature.MultiColor`).
/// A property the server does not read leaves the form Unsupported: it never widens to every player.
bool applyPlayerProperty(const QString &property, PlayerSpec &spec)
{
    using K = PlayerSpec::Kind;
    const QString prop = property.trimmed();
    if (prop == QLatin1String("Chosen")) {
        spec.kind = K::ChosenPlayer;
    } else if (prop == QLatin1String("withMostLife")) {
        spec.kind = K::HighestLife; // the players tied for the most life, as Player.lifeEQX
    } else if (prop == QLatin1String("ActivePlayer")) {
        spec.kind = K::ActivePlayer;
    } else if (prop == QLatin1String("SourceController")) {
        spec.kind = K::SourceController;
    } else if (prop == QLatin1String("CardOwner")) {
        spec.kind = K::CardOwner;
    } else if (prop == QLatin1String("NextPlayerToYourRight")) {
        spec.kind = K::NextPlayerToYourRight;
    } else if (prop == QLatin1String("ChoosingPlayer")) {
        spec.kind = K::ChoosingPlayer;
    } else if (prop == QLatin1String("IsCorrupted")) {
        spec.kind = K::IsCorrupted;
    } else if (prop == QLatin1String("MaxSpeed")) {
        spec.kind = K::AtMaxSpeed;
    } else if (prop == QLatin1String("!MaxSpeed")) {
        spec.kind = K::NotAtMaxSpeed;
    } else if (prop == QLatin1String("EnchantedBy")) {
        spec.kind = K::EnchantedPlayer;
    } else if (prop == QLatin1String("EnchantedController")) {
        spec.kind = K::EnchantedController;
    } else if (prop == QLatin1String("IsRemembered")) {
        spec.kind = K::IsRemembered;
    } else if (prop == QLatin1String("!IsRemembered")) {
        spec.kind = K::IsRemembered;
        spec.negated = true;
    } else if (prop == QLatin1String("LostLifeThisTurn")) {
        spec.kind = K::LostLifeThisTurn;
    } else if (prop == QLatin1String("lifeEQX")) {
        spec.kind = K::HighestLife;
    } else if (prop.startsWith(QLatin1String("controlsCreature."))) {
        spec.kind = K::ControlsCreature;
        spec.selector = ValidSelector::parse(prop.mid(17));
    } else if (prop.startsWith(QLatin1String("controlsPermanent."))) {
        spec.kind = K::ControlsPermanent;
        spec.selector = ValidSelector::parse(prop.mid(18));
    } else {
        return false;
    }
    // A filter the selector parser can't read in full is not one the server can judge.
    if ((spec.kind == K::ControlsCreature || spec.kind == K::ControlsPermanent) &&
        !spec.selector.unsupported.isEmpty()) {
        spec.kind = K::Unsupported;
        return false;
    }
    return true;
}

/// `Player.<property>`, `You.<property>`, `Opponent.<property>` or `Opponent+<property>`: a player base followed by
/// one property. The base is read first so every spelling of it works, then the property.
bool parsePropertyForm(const QString &form, PlayerSpec &spec)
{
    static const QStringList bases = {
        QStringLiteral("Player.Opponent"), QStringLiteral("Player.Other"), QStringLiteral("Player.You"),
        QStringLiteral("Player"),          QStringLiteral("You"),          QStringLiteral("Opponent")};
    for (const QString &base : bases) {
        if (!form.startsWith(base) || form.size() <= base.size()) {
            continue;
        }
        const QChar sep = form.at(base.size());
        if (sep != QLatin1Char('.') && sep != QLatin1Char('+')) {
            continue;
        }
        const PlayerSpec::Kind kind = baseKind(base);
        if (kind == PlayerSpec::Kind::Unsupported) {
            continue;
        }
        PlayerSpec parsed;
        if (!applyPlayerProperty(form.mid(base.size() + 1), parsed)) {
            continue; // another reader below may know the whole form
        }
        parsed.base = kind;
        spec.kind = parsed.kind;
        spec.selector = parsed.selector;
        spec.base = parsed.base;
        spec.negated = parsed.negated;
        return true;
    }
    // `.Chosen`: Forge writes the empty base for the plain chosen player.
    if (form.startsWith(QLatin1Char('.'))) {
        PlayerSpec parsed;
        if (applyPlayerProperty(form.mid(1), parsed)) {
            spec.kind = parsed.kind;
            spec.selector = parsed.selector;
            spec.base = parsed.base;
            spec.negated = parsed.negated;
            return true;
        }
    }
    return false;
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
    } else if (parsePropertyForm(f, spec)) {
    } else if (applyPlayerProperty(f, spec)) {
        // A bare property word (`SourceController`, `CardOwner`, `ActivePlayer`, `Chosen`...): every player base.
        spec.base = K::Each;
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
    } else if (f == QLatin1String("DelayTriggerRememberedController")) {
        // A delayed trigger's carried cards are this resolve's remembered set (card_script.cpp DELAY-S1).
        spec.kind = K::RememberedController;
    } else if (f == QLatin1String("NonRememberedOwner") || f == QLatin1String("NonRememberedController")) {
        // The players who are not the owner (controller) of a remembered card: each player who did not sacrifice,
        // discard and so on (Forge's NonRemembered* complement).
        spec.kind = f == QLatin1String("NonRememberedOwner") ? K::RememberedOwner : K::RememberedController;
        spec.negated = true;
    } else if (f == QLatin1String("OppNonRememberedController")) {
        spec.kind = K::RememberedController;
        spec.negated = true;
        spec.opponentsOnly = true;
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

bool PlayerSpec::namesOwner() const
{
    switch (kind) {
        case Kind::You:
        case Kind::Each:
        case Kind::Opponents:
        case Kind::ChosenPlayer:
        case Kind::TargetedPlayer:
        case Kind::TriggeredPlayer:
        case Kind::TriggeredTarget:
        case Kind::TriggeredDefendingPlayer:
            return true;
        case Kind::Unsupported:
            // H10a: ParentTarget is read as the chain's targeted player.
            return form == QLatin1String("ParentTarget");
        default:
            return false;
    }
}

Match PlayerSpec::matchesOwner(const CardFacts &facts) const
{
    // One named player: the owner must be it. An owner or id the facts don't carry is Unknown, never No.
    auto single = [&facts](int id) -> Match {
        return (!facts.ownerKnown || facts.ownerId < 0 || id < 0) ? Match::Unknown
               : facts.ownerId == id                              ? Match::Yes
                                                                  : Match::No;
    };
    switch (kind) {
        case Kind::You:
            return !facts.ownerKnown ? Match::Unknown : facts.youOwn ? Match::Yes : Match::No;
        case Kind::Opponents:
            // Every player but the caster: a known owner that isn't you is one of them.
            return !facts.ownerKnown ? Match::Unknown : facts.youOwn ? Match::No : Match::Yes;
        case Kind::Each:
            return facts.ownerKnown ? Match::Yes : Match::Unknown;
        case Kind::ChosenPlayer:
            return single(facts.ownedBy.chosen);
        case Kind::TargetedPlayer:
            return single(facts.ownedBy.targeted);
        case Kind::TriggeredPlayer:
            return single(facts.ownedBy.triggered);
        case Kind::TriggeredTarget:
            return single(facts.ownedBy.triggeredTarget);
        case Kind::TriggeredDefendingPlayer:
            return single(facts.ownedBy.triggeredDefender);
        default:
            break;
    }
    return form == QLatin1String("ParentTarget") ? single(facts.ownedBy.parentTarget) : Match::Unknown;
}

} // namespace rules
