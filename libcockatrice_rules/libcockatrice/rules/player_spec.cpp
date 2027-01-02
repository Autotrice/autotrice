// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "player_spec.h"

#include "repeat_each.h"

#include <QHash>

namespace rules
{

namespace
{
/// `A & B`: every player the parts name. Only `You` and the Triggered* forms combine here - the chain-target
/// words (`Targeted & You`) are read elsewhere - and a part no reader knows refuses the whole value.
bool parseCombinedForm(const QString &form, PlayerSpec &spec)
{
    const QStringList pieces = PlayerSpec::joinedParts(form);
    if (pieces.isEmpty()) {
        return false;
    }
    QList<PlayerSpec> parts;
    for (const QString &piece : pieces) {
        const PlayerSpec part = PlayerSpec::parse(piece);
        if (part.kind == PlayerSpec::Kind::Unsupported || part.kind == PlayerSpec::Kind::Combined ||
            (part.kind != PlayerSpec::Kind::You && !part.usesTriggered())) {
            return false;
        }
        parts.append(part);
    }
    if (parts.size() < 2) {
        return false;
    }
    spec.kind = PlayerSpec::Kind::Combined;
    spec.parts = parts;
    return true;
}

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

/// `Player.Opponent+withMoreLandsThanYou` / `Opponent.withMoreLandsThanYou`, `Player.hasMoreLife` /
/// `Opponent.hasMoreLife`: a player base followed by a property that compares with the source's controller. The
/// base is read by the ordinary parser, so every spelling of it works (`Player` is every player, `Opponent` /
/// `Player.Opponent` / `Player.Other` are the caster's opponents).
bool parseMoreLandsForm(const QString &form, PlayerSpec &spec)
{
    static const QHash<QString, PlayerSpec::Kind> props = {
        {QStringLiteral("withMoreLandsThanYou"), PlayerSpec::Kind::MoreLandsThanYou},
        {QStringLiteral("hasMoreLife"), PlayerSpec::Kind::MoreLifeThanYou},
        {QStringLiteral("hasMoreLifeThanYou"), PlayerSpec::Kind::MoreLifeThanYou},
    };
    QString prop;
    for (auto it = props.cbegin(); it != props.cend(); ++it) {
        if (form.endsWith(it.key())) {
            prop = it.key();
            break;
        }
    }
    if (prop.isEmpty()) {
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
    spec.kind = props.value(prop);
    spec.opponentsOnly = base.kind == PlayerSpec::Kind::Opponents;
    return true;
}

/// `withMore<count>Than<player>` / `hasMore<count>Than<player>` / `hasFewer<count>Than<player>`: the count comparison
/// a player form carries (`Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanTriggeredPlayer`). Fills @p count,
/// @p fewer and the reference form @p compareTo; false for any other property.
bool parseCompareProp(const QString &prop, PlayerSpec::CompareCount &count, bool &fewer, QString &compareTo)
{
    using C = PlayerSpec::CompareCount;
    QString rest;
    if (prop.startsWith(QLatin1String("withMore"))) {
        rest = prop.mid(8);
        fewer = false;
    } else if (prop.startsWith(QLatin1String("hasMore"))) {
        rest = prop.mid(7);
        fewer = false;
    } else if (prop.startsWith(QLatin1String("hasFewer"))) {
        rest = prop.mid(8);
        fewer = true;
    } else {
        return false;
    }
    const int than = rest.indexOf(QLatin1String("Than"));
    if (than <= 0) {
        return false;
    }
    static const QHash<QString, C> counts = {
        {QStringLiteral("Creatures"), C::Creatures},
        {QStringLiteral("Lands"), C::Lands},
        {QStringLiteral("Life"), C::Life},
        {QStringLiteral("CardsInHand"), C::CardsInHand},
        {QStringLiteral("CreaturesInYard"), C::CreatureCardsInYard},
    };
    const C what = counts.value(rest.left(than), C::None);
    const QString reference = rest.mid(than + 4).trimmed();
    if (what == C::None || reference.isEmpty()) {
        return false;
    }
    count = what;
    compareTo = reference;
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

/// `..._GE1` / `_EQ0` / `_LE2` (or Forge's spaced `... GE1`): a trailing comparison on how many the property names.
/// Splits it off the property text; a suffix that is not one keeps the whole property.
bool splitCountSuffix(const QString &property, QString &base, PlayerSpec::CountCompare &compare, int &amount)
{
    int underscore = property.lastIndexOf(QLatin1Char('_'));
    if (underscore <= 0) {
        // Davros, Dalek Creator writes `Opponent.LostLifeThisTurn GE3`: the comparison follows a space.
        underscore = property.lastIndexOf(QLatin1Char(' '));
    }
    if (underscore <= 0) {
        return false;
    }
    const QString suffix = property.mid(underscore + 1);
    for (const auto &[word, cmp] : {std::pair{QStringLiteral("GE"), PlayerSpec::CountCompare::AtLeast},
                                    std::pair{QStringLiteral("LE"), PlayerSpec::CountCompare::AtMost},
                                    std::pair{QStringLiteral("EQ"), PlayerSpec::CountCompare::Exactly}}) {
        if (!suffix.startsWith(word)) {
            continue;
        }
        bool ok = false;
        const int n = suffix.mid(word.size()).toInt(&ok);
        if (!ok) {
            return false; // `_EQX` and kin: X is an SVar the parser cannot read, so the form stays unsupported
        }
        base = property.left(underscore);
        compare = cmp;
        amount = n;
        return true;
    }
    return false;
}

/// One property after a player base (`Player.Chosen`, `Opponent.IsCorrupted`, `Player.controlsCreature.MultiColor`).
/// A property the server does not read leaves the form Unsupported: it never widens to every player.
bool applyPlayerProperty(const QString &property, PlayerSpec &spec)
{
    using K = PlayerSpec::Kind;
    QString prop = property.trimmed();
    PlayerSpec::CountCompare countCompare = PlayerSpec::CountCompare::None;
    int countAmount = 0;
    {
        QString base;
        if (splitCountSuffix(prop, base, countCompare, countAmount)) {
            prop = base;
        } else if (prop == QLatin1String("controlsCreature_EQX")) {
            // `Player.controlsCreature_EQX`: the players who control the fewest creatures (Gor Muldrak's token
            // owner). X is the minimum, which only the SVar `PlayerCountPlayers$LowestValid ...` names; the Token
            // check in script_support accepts the form only with that X.
            spec.kind = K::MostOfType;
            spec.fewest = true;
            spec.selector = ValidSelector::parse(QStringLiteral("Creature"));
            return true;
        } else if (prop.endsWith(QLatin1String("_EQX")) || prop.endsWith(QLatin1String("_GEX")) ||
                   prop.endsWith(QLatin1String("_LEX"))) {
            return false; // an X count needs the SVar's value, which the parser cannot see
        }
    }
    if (prop == QLatin1String("Chosen")) {
        spec.kind = K::ChosenPlayer;
    } else if (prop == QLatin1String("NonTargeted")) {
        // `Player.NonTargeted` (Death by Dragons): every player but the one this link targets.
        spec.kind = K::NotTargetedPlayer;
    } else if (prop == QLatin1String("NonTargetedController")) {
        // `NonTargetedController` (Fractured Identity): every player but the target's controller.
        spec.kind = K::NonTargetedController;
    } else if (prop == QLatin1String("withMostLife")) {
        spec.kind = K::HighestLife; // the players tied for the most life, as Player.lifeEQX
    } else if (prop == QLatin1String("withLowestLife")) {
        spec.kind = K::HighestLife; // the players tied for the least life: the same scan, read from the other end
        spec.lowestLife = true;
    } else if (prop == QLatin1String("ActivePlayer") || prop == QLatin1String("Active")) {
        // `Player.Active` is Forge's short spelling of `Player.ActivePlayer` (Glyph of Reincarnation's `OwnedBy`).
        spec.kind = K::ActivePlayer;
    } else if (prop == QLatin1String("SourceController")) {
        spec.kind = K::SourceController;
    } else if (prop == QLatin1String("CardController")) {
        // The controller of the card the effect is on (a spell: its caster), the same player as SourceController.
        spec.kind = K::SourceController;
    } else if (prop == QLatin1String("CardOwner")) {
        spec.kind = K::CardOwner;
    } else if (prop == QLatin1String("!CardOwner")) {
        // `Player.!CardOwner`: every player but the source card's owner (Crown of Doom's GainControl).
        spec.kind = K::CardOwner;
        spec.negated = true;
    } else if (prop == QLatin1String("NextPlayerToYourRight")) {
        spec.kind = K::NextPlayerToYourRight;
    } else if (prop == QLatin1String("NextOpponentToYourLeft")) {
        spec.kind = K::NextOpponentToYourLeft;
    } else if (prop == QLatin1String("ChoosingPlayer")) {
        spec.kind = K::ChoosingPlayer;
    } else if (prop == QLatin1String("IsCorrupted")) {
        spec.kind = K::IsCorrupted;
    } else if (prop == QLatin1String("MaxSpeed")) {
        spec.kind = K::AtMaxSpeed;
    } else if (prop == QLatin1String("!MaxSpeed")) {
        spec.kind = K::NotAtMaxSpeed;
    } else if (prop.startsWith(QLatin1String("NotedFor")) && prop.size() > 8) {
        spec.kind = K::NotedFor;
        spec.notedName = prop.mid(8);
    } else if (prop == QLatin1String("isMonarch")) {
        // `Player.isMonarch`: M'Baku's "if that player is the monarch" (ConditionPlayerContains$).
        spec.kind = K::IsMonarch;
    } else if (prop == QLatin1String("EnchantedBy")) {
        spec.kind = K::EnchantedPlayer;
    } else if (prop == QLatin1String("!EnchantedBy")) {
        // `Player.!EnchantedBy`: every player (of the base) the source Aura is not attached to.
        spec.kind = K::EnchantedPlayer;
        spec.negated = true;
    } else if (prop == QLatin1String("EnchantedController")) {
        spec.kind = K::EnchantedController;
    } else if (prop == QLatin1String("OriginalHostController")) {
        spec.kind = K::OriginalHostController;
    } else if (prop == QLatin1String("IsRemembered")) {
        spec.kind = K::IsRemembered;
    } else if (prop == QLatin1String("!IsRemembered")) {
        spec.kind = K::IsRemembered;
        spec.negated = true;
    } else if (prop == QLatin1String("CardsInHandAtBeginningOfTurn")) {
        spec.kind = K::CardsInHandAtTurnStart;
    } else if (prop == QLatin1String("!CardsInHandAtBeginningOfTurn")) {
        spec.kind = K::CardsInHandAtTurnStart;
        spec.negated = true;
    } else if (prop == QLatin1String("LostLifeThisTurn")) {
        spec.kind = K::LostLifeThisTurn;
    } else if (prop == QLatin1String("TappedLandForManaThisTurn")) {
        spec.kind = K::TappedLandForManaThisTurn;
    } else if (prop == QLatin1String("attackedBySourceThisTurn")) {
        // Angel of Destiny: `LosesGame | Defined$ Player.attackedBySourceThisTurn` names the players the source
        // (the attacking permanent) attacked this turn; the turn history keeps that record.
        spec.kind = K::AttackedBySourceThisTurn;
    } else if (prop == QLatin1String("lifeEQX")) {
        spec.kind = K::HighestLife;
    } else if (prop.startsWith(QLatin1String("lifeEQ"))) {
        // `Player.lifeEQ<N>`: exactly N life. `lifeEQX` above is the highest life total, the only X the resolver reads.
        bool ok = false;
        const int life = prop.mid(6).toInt(&ok);
        if (!ok) {
            return false;
        }
        spec.kind = K::LifeEquals;
        spec.amount = life;
    } else if (prop.startsWith(QLatin1String("withMostType"))) {
        // `Player.withMostType<Type>` / `...Only`: the players controlling the most permanents of that type.
        QString type = prop.mid(12);
        const QString only = QStringLiteral("Only");
        if (type.endsWith(only)) {
            spec.uniqueOnly = true;
            type.chop(only.size());
        }
        if (type.isEmpty()) {
            return false;
        }
        spec.kind = K::MostOfType;
        spec.selector = ValidSelector::parse(type);
    } else if (prop == QLatin1String("withMostCardsInHand")) {
        spec.kind = K::MostCardsInHand;
    } else if (prop == QLatin1String("withFewerCardsInHandThanMost")) {
        spec.kind = K::MostCardsInHand;
        spec.belowMost = true;
    } else if (prop == QLatin1String("controlsEnchantment")) {
        // `Player.controlsEnchantment`: the player controls an Enchantment permanent.
        spec.kind = K::ControlsPermanent;
        spec.selector = ValidSelector::parse(QStringLiteral("Enchantment"));
    } else if (prop.startsWith(QLatin1String("controlsCreature."))) {
        spec.kind = K::ControlsCreature;
        // The scan reads a board, so combat references (`attacking You`) are answerable. A bare property word
        // (`powerGE4`) has no base of its own: the creature base is what it tests.
        const QString text = prop.mid(17);
        spec.selector = ValidSelector::parse(text, {.allowCombatRefs = true});
        if (!spec.selector.isSupported()) {
            const ValidSelector withBase =
                ValidSelector::parse(QStringLiteral("Creature.") + text, {.allowCombatRefs = true});
            if (withBase.isSupported()) {
                spec.selector = withBase;
            }
        }
    } else if (prop.startsWith(QLatin1String("controlsPermanent."))) {
        spec.kind = K::ControlsPermanent;
        const QString text = prop.mid(18);
        spec.selector = ValidSelector::parse(text);
        if (!spec.selector.isSupported()) {
            const ValidSelector withBase = ValidSelector::parse(QStringLiteral("Card.") + text);
            if (withBase.isSupported()) {
                spec.selector = withBase;
            }
        }
    } else if (prop.startsWith(QLatin1String("controls")) && prop.size() > 8) {
        // `controls<Type>`: any other permanent word (`controlsElf`, `controlsLegendary.Creature`, a bare
        // `controlsCreature` left by a count suffix) is the controls scan over that selector. Comma
        // alternatives are an OR of the properties (`controlsEnchantment,controlsArtifact`): each part starts
        // from the shared `controls` head, so the selectors are joined with a comma.
        QStringList words = prop.mid(8).split(QLatin1Char(','));
        for (QString &word : words) {
            word = word.trimmed();
            if (word.startsWith(QLatin1String("controls")) && word.size() > 8) {
                word = word.mid(8);
            }
        }
        spec.kind = K::ControlsPermanent;
        spec.selector = ValidSelector::parse(words.join(QLatin1Char(',')));
    } else if (prop.startsWith(QLatin1String("HasCardsInHand"))) {
        // `HasCardsInHand_Card` / `HasCardsInHand.Creature`: the player's hand counted over that selector.
        QString handSelector = prop.mid(15);
        if (handSelector.startsWith(QLatin1Char('.')) || handSelector.startsWith(QLatin1Char('_'))) {
            handSelector = handSelector.mid(1);
        }
        spec.kind = K::HandCount;
        spec.selector = ValidSelector::parse(handSelector.isEmpty() ? QStringLiteral("Card") : handSelector);
    } else {
        return false;
    }
    // A filter the selector parser can't read in full is not one the server can judge.
    if ((spec.kind == K::ControlsCreature || spec.kind == K::ControlsPermanent || spec.kind == K::MostOfType ||
         spec.kind == K::HandCount) &&
        !spec.selector.unsupported.isEmpty()) {
        spec.kind = K::Unsupported;
        return false;
    }
    // The count suffix belongs to the kinds that count: anywhere else it would be silently dropped.
    const bool countable = spec.kind == K::ControlsCreature || spec.kind == K::ControlsPermanent ||
                           spec.kind == K::HandCount || spec.kind == K::LostLifeThisTurn;
    if (countCompare != PlayerSpec::CountCompare::None && !countable) {
        spec.kind = K::Unsupported;
        return false;
    }
    spec.countCompare = countCompare;
    spec.countAmount = countAmount;
    return true;
}

/// Two or more counted board properties joined with `+` (`controlsLegendary.Creature_EQ0+
/// controlsPlaneswalker_LE0`, Nicol Bolas, Dragon-God's ultimate): the player must satisfy every one. Read only when
/// every piece is a counted board property the single-property reader knows; the first fills @p spec and the rest go
/// in `allOf`.
bool applyCountedProperties(const QString &property, PlayerSpec &spec)
{
    using K = PlayerSpec::Kind;
    const QStringList pieces = property.split(QLatin1Char('+'));
    if (pieces.size() < 2) {
        return false;
    }
    QList<PlayerSpec> parsed;
    for (const QString &piece : pieces) {
        PlayerSpec each;
        const QString text = piece.trimmed();
        if (!text.startsWith(QLatin1String("controls")) || !applyPlayerProperty(text, each) ||
            (each.kind != K::ControlsCreature && each.kind != K::ControlsPermanent)) {
            return false;
        }
        parsed.append(each);
    }
    spec = parsed.first();
    parsed.removeFirst();
    spec.allOf = parsed;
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
        if (!applyCountedProperties(form.mid(base.size() + 1), parsed) &&
            !applyPlayerProperty(form.mid(base.size() + 1), parsed)) {
            continue; // another reader below may know the whole form
        }
        parsed.base = kind;
        spec.allOf = parsed.allOf;
        spec.kind = parsed.kind;
        spec.selector = parsed.selector;
        spec.notedName = parsed.notedName;
        spec.base = parsed.base;
        spec.negated = parsed.negated;
        spec.uniqueOnly = parsed.uniqueOnly;
        spec.fewest = parsed.fewest;
        spec.belowMost = parsed.belowMost;
        spec.lowestLife = parsed.lowestLife;
        spec.amount = parsed.amount;
        spec.countCompare = parsed.countCompare;
        spec.countAmount = parsed.countAmount;
        return true;
    }
    // `.Chosen`: Forge writes the empty base for the plain chosen player.
    if (form.startsWith(QLatin1Char('.'))) {
        PlayerSpec parsed;
        if (applyPlayerProperty(form.mid(1), parsed)) {
            spec.kind = parsed.kind;
            spec.selector = parsed.selector;
            spec.notedName = parsed.notedName;
            spec.base = parsed.base;
            spec.negated = parsed.negated;
            spec.uniqueOnly = parsed.uniqueOnly;
            spec.fewest = parsed.fewest;
            spec.amount = parsed.amount;
            spec.countCompare = parsed.countCompare;
            spec.countAmount = parsed.countAmount;
            return true;
        }
    }
    return false;
}
} // namespace

bool PlayerSpec::isRememberedOpponentWord(const QString &value)
{
    const QString f = value.trimmed();
    return f == QLatin1String("RememberedOwner.Opponent") || f == QLatin1String("RememberedController.Opponent");
}

QStringList PlayerSpec::joinedParts(const QString &value)
{
    const QString f = value.trimmed();
    if (!f.contains(QLatin1String(" & "))) {
        return {};
    }
    QStringList parts;
    for (const QString &piece : f.split(QLatin1String(" & "))) {
        const QString part = piece.trimmed();
        if (part.isEmpty()) {
            return {};
        }
        parts.append(part);
    }
    return parts;
}

PlayerSpec PlayerSpec::parse(const QString &value)
{
    PlayerSpec spec;
    spec.form = value.trimmed();
    const QString &f = spec.form;
    using K = Kind;
    if (parseCombinedForm(f, spec)) {
    } else if (parseSpawnerForm(f, spec)) {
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
    } else if (f == QLatin1String("You") || f == QLatin1String("Player.You")) {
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
               f == QLatin1String("ThisTargetedPlayer") || f == QLatin1String("Player.targetedBy")) {
        // Player.targetedBy is Forge's property spelling of the link's targeted player.
        spec.kind = K::TargetedPlayer;
    } else if (f == QLatin1String("TargetedAndYou")) {
        spec.kind = K::TargetedAndYou;
    } else if (f == QLatin1String(".Chosen,You")) {
        spec.kind = K::ChosenAndYou;
    } else if (f == QLatin1String("TargetedOrController")) {
        spec.kind = K::TargetedOrController;
    } else if (f == QLatin1String("ParentTargetedController")) {
        // The controller of the parent link's target. The chain checks keep it to a link behind a lone parent
        // target (parentTargetPlayerSupported), as they do ParentTarget.
        spec.kind = K::ParentTargetedController;
    } else if (f == QLatin1String("ImprintedController")) {
        spec.kind = K::ImprintedController;
    } else if (f == QLatin1String("ImprintedOwner")) {
        spec.kind = K::ImprintedOwner;
    } else if (f == QLatin1String("ChosenCardController")) {
        spec.kind = K::ChosenCardController;
    } else if (f == QLatin1String("OriginalHostController")) {
        spec.kind = K::OriginalHostController;
    } else if (f == QLatin1String("RememberedOwner")) {
        spec.kind = K::RememberedOwner;
    } else if (f == QLatin1String("RememberedController")) {
        spec.kind = K::RememberedController;
    } else if (f == QLatin1String("DelayTriggerRememberedController")) {
        // A delayed trigger's carried cards are this resolve's remembered set (card_script.cpp).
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
    } else if (f == QLatin1String("TriggeredCardController") || f == QLatin1String("TriggeredCardLKIController")) {
        // TriggeredCardLKIController is Forge's last-known-information spelling of the same recorded controller.
        spec.kind = K::TriggeredCardController;
    } else if (f == QLatin1String("TriggeredCardOwner")) {
        spec.kind = K::TriggeredCardOwner;
    } else if (f == QLatin1String("TriggeredCardOpponent")) {
        spec.kind = K::TriggeredCardOpponent;
    } else if (f == QLatin1String("NonTriggeredCardController")) {
        spec.kind = K::NonTriggeredCardController;
    } else if (f == QLatin1String("NonTriggeredCardOwner")) {
        spec.kind = K::NonTriggeredCardOwner;
    } else if (f == QLatin1String("TriggeredTargetController")) {
        spec.kind = K::TriggeredTargetController;
    } else if (f == QLatin1String("TriggeredAttackerOwner")) {
        spec.kind = K::TriggeredAttackerOwner;
    } else if (f == QLatin1String("TriggeredDefendingPlayer") || f == QLatin1String("TriggeredAttackedTarget") ||
               f == QLatin1String("TriggeredDefender") || f == QLatin1String("DefendingPlayer")) {
        // TriggeredAttackedTarget names the attacked player, or the controller of the attacked planeswalker;
        // TriggeredDefender is the same player. DefendingPlayer is Forge's short spelling, which the server's
        // chooser also normalizes to TriggeredDefendingPlayer (defined_choosers.h).
        spec.kind = K::TriggeredDefendingPlayer;
    } else if (f == QLatin1String("TriggeredAttackerController") || f == QLatin1String("TriggeredAttackingPlayer") ||
               f == QLatin1String("AttackingPlayer")) {
        spec.kind = K::TriggeredAttackerController;
    } else if (f == QLatin1String("TriggeredBlockerController")) {
        spec.kind = K::TriggeredBlockerController;
    } else if (f == QLatin1String("TriggeredTarget")) {
        spec.kind = K::TriggeredTarget;
    } else if (f == QLatin1String("TriggeredTargets")) {
        // The plural spelling: every damaged player of a batch trigger, not the one.
        spec.kind = K::TriggeredTargets;
    } else if (f == QLatin1String("TriggeredOpponentVotedSame")) {
        spec.kind = K::TriggeredOpponentVotedSame;
    } else if (f == QLatin1String("TriggeredOpponentVotedDiff")) {
        spec.kind = K::TriggeredOpponentVotedDiff;
    } else if (f == QLatin1String("TriggeredSourceController") || f == QLatin1String("TriggeredSourcesController") ||
               f == QLatin1String("TriggeredSourceSAController") ||
               f == QLatin1String("TriggeredSpellAbilityController")) {
        // TriggeredSourcesController is the controller of the sources a batch trigger saw; the record keeps one
        // source controller, which is every one of them when they agree. TriggeredSourceSAController is the
        // controller of the triggering spell or ability, the same recorded field for BecomesTarget.
        // TriggeredSpellAbilityController is Forge's spelling of that spell ability's controller.
        spec.kind = K::TriggeredSourceController;
    } else if (f == QLatin1String("TriggeredCauseController")) {
        // The controller of the spell or ability that caused the event (a discard), as recorded when it happened.
        spec.kind = K::TriggeredCauseController;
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
        QString inner = f.mid(f.indexOf(QLatin1Char(' ')) + 1).trimmed();
        PlayerSpec::CompareCount count = PlayerSpec::CompareCount::None;
        bool fewer = false;
        QString compareTo;
        const int plus = inner.lastIndexOf(QLatin1Char('+'));
        if (plus > 0 && parseCompareProp(inner.mid(plus + 1), count, fewer, compareTo)) {
            inner = inner.left(plus);
        }
        if (count != PlayerSpec::CompareCount::None) {
            // The target picker enforces the comparison against the offered trigger's player. Another reference
            // (or a trigger the context can't name) has no reader there, so it stays unsupported rather than
            // dropping the restriction.
            if (compareTo != QLatin1String("TriggeredPlayer")) {
                return spec;
            }
            // The players are picked at resolve: the shared player reader reads this as every player, and the
            // picker keeps the opponents-of-the-trigger base and the count comparison (server_card_effects).
            spec.kind = K::Each;
            spec.opponentsOnly = true;
            spec.compareCount = count;
            spec.compareFewer = fewer;
            spec.compareToForm = compareTo;
            spec.innerForm = inner;
            return spec;
        }
        spec.kind = K::OpponentOf;
        spec.innerForm = inner;
    } else if (f.endsWith(QLatin1String(".Opponent")) &&
               (f.startsWith(QLatin1String("ImprintedOwner")) || f.startsWith(QLatin1String("ImprintedController")))) {
        // `ImprintedOwner.Opponent`: the opponents of the player that word names (read as `OpponentOf <word>`).
        const QString inner = f.left(f.size() - 9);
        if (inner == QLatin1String("ImprintedOwner") || inner == QLatin1String("ImprintedController")) {
            spec.kind = K::OpponentOf;
            spec.innerForm = inner;
        }
    } else if (f == QLatin1String("Player.LostLifeThisTurn") || f == QLatin1String("LostLifeThisTurn")) {
        spec.kind = K::LostLifeThisTurn;
    }
    return spec;
}

bool PlayerSpec::usesTriggered() const
{
    if (hasPlayerCompare()) {
        // A compared form is read by the target picker, which enforces the comparison; the plain player resolver
        // drops it, so it is not a form an effect may name as its subject.
        return false;
    }
    if (kind == Kind::OpponentOf) {
        return PlayerSpec::parse(innerForm).usesTriggered();
    }
    if (kind == Kind::Combined) {
        for (const PlayerSpec &part : parts) {
            if (part.usesTriggered()) {
                return true;
            }
        }
        return false;
    }
    return kind == Kind::TriggeredPlayer || kind == Kind::TriggeredActivator || kind == Kind::TriggeredCardController ||
           kind == Kind::TriggeredCardOwner || kind == Kind::TriggeredCardOpponent ||
           kind == Kind::NonTriggeredCardController || kind == Kind::NonTriggeredCardOwner ||
           kind == Kind::TriggeredAttackerOwner || kind == Kind::TriggeredTargetController ||
           kind == Kind::TriggeredDefendingPlayer || kind == Kind::TriggeredAttackerController ||
           kind == Kind::TriggeredBlockerController || kind == Kind::TriggeredTarget ||
           kind == Kind::TriggeredTargets || kind == Kind::TriggeredSourceController ||
           kind == Kind::TriggeredCauseController || kind == Kind::TriggeredOpponentVotedSame ||
           kind == Kind::TriggeredOpponentVotedDiff;
}

bool PlayerSpec::namesOnePlayer() const
{
    if (form.isEmpty() || hasPlayerCompare()) {
        return false;
    }
    // The kinds that always name several players (or none): the same ones the server's shared chooser refuses.
    switch (kind) {
        case Kind::Unsupported:
        case Kind::Each:
        case Kind::Opponents:
        case Kind::OppNonTriggeredTarget:
        case Kind::TriggeredOpponentVotedSame:
        case Kind::TriggeredOpponentVotedDiff:
            return false;
        default:
            return true;
    }
}

QString PlayerSpec::topOfLibraryPlayer(const QString &defined)
{
    const QString value = defined.trimmed();
    for (const QString &prefix : {QStringLiteral("ValidLibrary Card.TopLibrary+ControlledBy "),
                                  QStringLiteral("ValidLibrary Card.TopLibrary+OwnedBy ")}) {
        if (value.startsWith(prefix)) {
            const QString who = value.mid(prefix.size()).trimmed();
            return PlayerSpec::parse(who).namesOnePlayer() ? who : QString();
        }
    }
    return {};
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
        case Kind::TriggeredTargets:
        case Kind::TriggeredDefendingPlayer:
        case Kind::ActivePlayer:
            return true;
        case Kind::NotedFor:
            // Only the plain `Player.NotedFor<name>` form is judged (matchesOwner); a negated or narrowed one is not.
            return !negated && base == Kind::Each;
        case Kind::Unsupported:
            // ParentTarget is read as the chain's targeted player.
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
            return single(facts.coldData().ownedBy.chosen);
        case Kind::TargetedPlayer:
            return single(facts.coldData().ownedBy.targeted);
        case Kind::TriggeredPlayer:
            return single(facts.coldData().ownedBy.triggered);
        case Kind::TargetedController:
            return single(facts.coldData().ownedBy.targetedController);
        case Kind::TriggeredTarget:
            return single(facts.coldData().ownedBy.triggeredTarget);
        case Kind::TriggeredDefendingPlayer:
            return single(facts.coldData().ownedBy.triggeredDefender);
        case Kind::ActivePlayer:
            return single(facts.activePlayerId);
        case Kind::NotedFor:
            // The owner is one of the players noted under the name (an unnoted name is nobody).
            return (!facts.notedPlayersKnown || !facts.ownerKnown || facts.ownerId < 0 || negated || base != Kind::Each)
                       ? Match::Unknown
                   : facts.coldData().notedPlayers.value(notedName).contains(facts.ownerId) ? Match::Yes
                                                                                            : Match::No;
        default:
            break;
    }
    return form == QLatin1String("ParentTarget") ? single(facts.coldData().ownedBy.parentTarget) : Match::Unknown;
}

} // namespace rules
