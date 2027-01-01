// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "unless_spec.h"

#include "defined_spec.h"
#include "player_spec.h"
#include "refusal_reason.h"
#include "repeat_each.h"
#include "valid_selector.h"

#include <QRegularExpression>
#include <algorithm>
#include <utility>

namespace rules
{

namespace
{
const QRegularExpression &waterbendCost()
{
    static const QRegularExpression re(QStringLiteral("^Waterbend<([1-9][0-9]*)>$"));
    return re;
}

bool isUnlessKey(const QString &key)
{
    return key == QLatin1String("UnlessCost") || key == QLatin1String("UnlessPayer") ||
           key == QLatin1String("UnlessSwitched") || key == QLatin1String("UnlessPerCounter") ||
           key == QLatin1String("UnlessTriggerCost") || key == QLatin1String("UnlessResolveSubs");
}

/// UNLESS-W24-6: a counter type name as the Forge cost words it (`OIL`, `P1P1`, `Stun`); `LOYALTY` is a planeswalker
/// cost, not an unless cost.
bool plainCounterType(const QString &type)
{
    static const QRegularExpression name{QStringLiteral("^[A-Za-z][A-Za-z0-9]*$")};
    return name.match(type).hasMatch() && type != QLatin1String("LOYALTY");
}

/// L1a: a payer written as a player form `Defined$` reads, other than the ones UnlessSpec names itself. Whether the
/// trigger fills it is checked by definedPlayerSupported(); the server resolves it with resolvePlayers.
bool isDefinedPayer(const QString &payer)
{
    using K = PlayerSpec::Kind;
    switch (PlayerSpec::parse(payer).kind) {
        case K::RememberedPlayers:
        case K::RememberedPlayer:     // a RepeatEach iteration's player or card controller (repeat_each.h)
        case K::RememberedController: // the controller of a card the source remembers (Cut the Tethers)
        case K::Opponents:
        case K::ChosenPlayer:
        case K::TriggeredCardOwner:
        case K::TriggeredCardController:    // the card that triggered, also spelled TriggeredCardLKIController
        case K::NonTriggeredCardController: // any player other than that card's controller (Ice Cave)
        case K::TriggeredDefendingPlayer:
        case K::TriggeredAttackerController:
        case K::TriggeredBlockerController:
        case K::TriggeredTarget:
        case K::TriggeredTargetController:
        case K::TriggeredSourceController:
        case K::EnchantedPlayer:
        case K::EnchantedController:
        case K::EnchantedOwner:
        case K::EquippedController:
        case K::EquippedOwner:
            return true;
        default:
            return false;
    }
}

/// G9b: `CARDNAME` / `NICKNAME`, the source of the ability.
bool isSourceSelector(const QString &selector)
{
    return isSourceName(selector);
}

/// The plural `Card.TriggeredSources`: every source of a damage batch, not the one object `Card.TriggeredSource` names.
bool isTriggeredSourceList(const QString &selector)
{
    return DefinedSpec::parse(selector.startsWith(QLatin1String("Card.")) ? selector.mid(5) : selector).plural;
}

/// t5b-cost-trigger: Forge cost words are not consistent about the case of a type (`ExileFromGrave<2/card>`), while
/// the selector parser is. Upper-cases a lone type word so both spellings mean the same card set.
QString normalizedCostSelector(const QString &selector)
{
    static const QStringList words = {
        QStringLiteral("card"),     QStringLiteral("permanent"),   QStringLiteral("creature"),
        QStringLiteral("artifact"), QStringLiteral("enchantment"), QStringLiteral("land"),
        QStringLiteral("instant"),  QStringLiteral("sorcery"),     QStringLiteral("planeswalker"),
        QStringLiteral("battle"),   QStringLiteral("kindred"),     QStringLiteral("tribal"),
        QStringLiteral("token"),    QStringLiteral("spell")};
    for (const QString &word : words) {
        if (selector.compare(word, Qt::CaseInsensitive) == 0) {
            return word.front().toUpper() + word.mid(1);
        }
    }
    return selector;
}

/// t8-038: one kind of non-mana cost part, and the piece still missing when the server cannot pay its shape yet.
/// `unless:cost`, `trigger-cost` and `mana-cost` all read parts through this one table, so a later slice of the
/// mechanism adds a form by changing an entry here (and its payment in linkOf/textOf), never by branching in a caller.
struct UnlessKindRow
{
    const char *kind;
    const char *missing; ///< why the shape is not paid yet; empty when payablePart reads it
};

const UnlessKindRow kCostPartKinds[] = {
    // Paid through paymentLink(): each shape is judged in payablePart.
    {"Sac", ""},
    {"Discard", ""},
    {"PayLife", ""},
    {"PayEnergy", ""},
    {"DamageYou", ""},
    {"Blight", ""},
    {"ExileAnyGrave", ""},
    {"ExiledMoveToGrave", ""},
    {"ExileFromHand", ""},
    {"PutCardToLibFromGrave", ""},
    {"PutCardToLibFromHand", ""},
    {"PutCardToLibFromSameGrave", ""},
    {"RemoveAnyCounter", ""},
    {"GainLife", ""},
    {"LifeTotalHalfUp", ""},
    {"Draw", ""},
    {"Mill", ""},
    {"Reveal", ""},
    {"tapXType", ""},
    {"SubCounter", ""},
    {"AddCounter", ""},
    {"Return", ""},
    {"ExileFromGrave", ""},
    {"CollectEvidence", ""},  // a graveyard pick whose mana values total the amount (MinTotalCMC$)
    {"Mana", ""},             // added to the mana cost; a `\\<count>` repeat needs its count at pay time
    {"AddMana", ""},          // t8-318: the cost is adding the mana (Braid of Fire's cumulative upkeep)
    {"Behold", ""},           // t8-318: one matching card from hand or a matching permanent the payer controls
    {"ExileFromStack", ""},   // t8-319: the resolving spell exiles itself (Dragon's Approach)
    {"ExileFromTop", ""},     // t8-319: exile the top card(s) of the payer's library (cumulative upkeep)
    {"FlipCoin", ""},         // t8-319: flip a coin N times; flipping is the payment (Karplusan Minotaur)
    {"GainControl", ""},      // t8-319: gain control of a permanent the payer picks (Herald of Leshrac)
    {"DefinedCost_Self", ""}, // t8-318: the source permanent's own mana cost, priced when the cost is planned
    // Known shapes nothing pays yet. The missing piece is what a later slice of this mechanism adds.
    // t8-838: a trigger's own `Forage` is paid (paymentLinks takes the payer's choice of the two payments).
    {"Forage", ""},
    {"Exile", ""}, // CR 118.3: the payer exiles N permanents they control (`Exile<1/Creature>`)
};

const UnlessKindRow *costPartKind(const QString &kind)
{
    for (const UnlessKindRow &each : kCostPartKinds) {
        if (kind == QLatin1String(each.kind)) {
            return &each;
        }
    }
    return nullptr;
}

/// UNLESS-COSTS: a non-mana part the resolver can pay through an effect link: a literal amount of at least one, and
/// for Discard and Sac a card type the server can read (Discard also takes `Hand` and `Random`). UNLESS-W24-6 adds
/// SubCounter and AddCounter on the source, and Return and ExileFromGrave of that many own cards of a type.
bool payablePart(const CostPart &part, const QMap<QString, QString> *svars = nullptr)
{
    // The shared table's unpaid kinds are refused here, before any shape is read: nothing pays them yet.
    if (const UnlessKindRow *known = costPartKind(part.kind); known && *known->missing) {
        return false;
    }
    if (part.kind == QLatin1String("Forage")) {
        // t8-838: forage is sacrifice a Food or exile three cards from your graveyard (CR 701.61); it takes no
        // arguments.
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("LifeTotalHalfUp")) {
        // t8-317: pay half your life, rounded up. The amount is worked out from the payer when the cost is planned,
        // so the part carries none here.
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (definedCostSource(part.kind)) {
        // t8-318: "pay its mana cost" (Disruption Aura, Essence Leak, Pendrell Flux). The mana is the source
        // permanent's own, known only when the cost is planned, so the part carries none here.
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    // t5b-cost-trigger: `Discard<0/Hand>` discards the whole hand, so its number is not a count to check (or pay).
    if (classifyCostPart(part).kind == CostPartKind::Discard && part.selector == QLatin1String("Hand")) {
        return true;
    }
    if (UnlessSpec::isVariableAmount(part)) {
        // G9c: `PayLife<X>`, `PayEnergy<X>`, `Sac<X/V>`, `Discard<X/V>`: the amount is an SVar CountExpr can read (a
        // counted value, or the paid X the payer picks).
        static const QRegularExpression name{QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$")};
        if (!svars || !name.match(part.amountText).hasMatch() || !svars->contains(part.amountText) ||
            !CountExpr::parseAmount(part.amountText, *svars).isSupported()) {
            return false;
        }
        using K = rules::CostPartKind;
        const K amountKind = classifyCostPart(part).kind;
        const bool takesAmount = amountKind == K::PayLife || amountKind == K::PayEnergy ||
                                 part.kind == QLatin1String("DamageYou") || amountKind == K::Discard ||
                                 amountKind == K::Sacrifice || part.kind == QLatin1String("Draw") ||
                                 amountKind == K::Reveal || amountKind == K::TapType || amountKind == K::SubCounter ||
                                 part.kind == QLatin1String("CollectEvidence"); // t8-967: `CollectEvidence<X>`
        if (!takesAmount || isSourceSelector(part.selector) || part.selector == QLatin1String("Hand") ||
            part.selector == QLatin1String("Random")) {
            return false;
        }
    } else if (part.amountIsX || part.amount < 1) {
        return false;
    }
    if (classifyCostPart(part).kind == CostPartKind::PayLife || part.kind == QLatin1String("DamageYou") ||
        classifyCostPart(part).kind == CostPartKind::PayEnergy) {
        return part.selector.isEmpty();
    }
    if (part.kind == QLatin1String("Blight")) {
        // `Blight<N>`: the payer puts N -1/-1 counters on one creature they control (the Blight link, Defined$ payer).
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("CollectEvidence")) {
        // `CollectEvidence<N>`: any number of the payer's graveyard cards whose mana values total at least a literal N.
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("ExileAnyGrave")) {
        // P3d1: "you may exile it" on a trigger about a card that moved: the one event card, from the graveyard it is
        // in. t5b-cost-trigger: the same for the trigger's card (a dies trigger's card is already in the graveyard).
        return part.amount == 1 && (part.selector == QLatin1String("Card.TriggeredNewCard") ||
                                    part.selector == QLatin1String("Card.TriggeredCard"));
    }
    if (part.kind == QLatin1String("ExiledMoveToGrave")) {
        // P3d1: "put a card an opponent owns from exile into its owner's graveyard": a literal count of the cards the
        // payer picks across the opponents' exile. t8-764: `Card.ExiledWithSource` picks among the cards this source
        // exiled that are still in exile (the server's exiled-with record); each goes to its owner's graveyard.
        return part.selector == QLatin1String("Card.OppOwn") || part.selector == QLatin1String("Card.ExiledWithSource");
    }
    if (classifyCostPart(part).kind == CostPartKind::ExileFromHand) {
        // t5b-cost-trigger: exile N cards of a type from the payer's hand (`All` is any card).
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            const QString one = each == QLatin1String("All") ? QStringLiteral("Card") : normalizedCostSelector(each);
            if (one.isEmpty() || !ValidSelector::parse(one).isSupported()) {
                return false;
            }
        }
        return !part.selector.isEmpty();
    }
    if (part.kind == QLatin1String("PutCardToLibFromGrave") || part.kind == QLatin1String("PutCardToLibFromHand")) {
        // t5b-cost-trigger: put N graveyard cards of a type at the bottom of the payer's library
        // (`PutCardToLibFromGrave<1/-1/Sorcery;Instant>`: amount / position / type). t5b-cost-unless adds the same
        // shape from the payer's hand (`PutCardToLibFromHand<1/0/Card>`).
        bool position = false;
        part.selector.toInt(&position);
        if (!position || part.description.isEmpty()) {
            return false;
        }
        for (const QString &each : part.description.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return part.amount >= 1;
    }
    if (part.kind == QLatin1String("PutCardToLibFromSameGrave")) {
        // t8-317: put N cards of a type from a single graveyard at the given library position (Jotun Grunt:
        // `PutCardToLibFromSameGrave<2/-1/Card>`). The payer picks the graveyard, then the cards from it.
        bool position = false;
        part.selector.toInt(&position);
        if (!position || part.description.isEmpty()) {
            return false;
        }
        for (const QString &each : part.description.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return part.amount >= 1;
    }
    if (classifyCostPart(part).kind == CostPartKind::GainLife) {
        // t8-317: an opponent gains the life (Wall of Shards); the payer picks which opponent.
        return part.description.isEmpty() &&
               (part.selector == QLatin1String("Player.Opponent") || part.selector == QLatin1String("Opponent"));
    }
    if (part.kind == QLatin1String("RemoveAnyCounter")) {
        // t5b-cost-trigger: `RemoveAnyCounter<1/Any/CARDNAME/this creature>`: one counter of any type from the source.
        // t8-317: `RemoveAnyCounter<1/Any/Permanent>`: one counter from a permanent the payer controls.
        if (part.amount != 1 || part.selector != QLatin1String("Any")) {
            return false;
        }
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || isSourceSelector(where)) {
            return true;
        }
        const QString own = where.contains(QLatin1String("YouCtrl")) ? where : where + QStringLiteral(".YouCtrl");
        return ValidSelector::parse(own).isSupported();
    }
    if (classifyCostPart(part).kind == CostPartKind::Sacrifice && isTriggeredSourceSelector(part.selector)) {
        // A plural `TriggeredSources` is one pick among the sources (t8-763).
        return part.amount == 1;
    }
    if (part.kind == QLatin1String("Draw")) {
        // G9b: `Draw<N/You>` (or `Draw<N>`): the payer draws N cards. t5b-cost-unless reads the player forms Forge
        // writes on unless costs too: `Player.Activator` is the activator (the player who controls the link, the
        // caster), and `Player.TriggeredPlayer` / `Player.TriggeredTarget` are the trigger's recorded players.
        return (part.selector.isEmpty() || part.selector == QLatin1String("You") ||
                part.selector == QLatin1String("Player.Activator") ||
                part.selector == QLatin1String("Player.TriggeredPlayer") ||
                part.selector == QLatin1String("Player.TriggeredTarget") ||
                part.selector == QLatin1String("Player.targetedBy")) &&
               part.description.isEmpty();
    }
    if (classifyCostPart(part).kind == CostPartKind::Mill) {
        // The payer mills N cards of their own library (Deep Spawn).
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (classifyCostPart(part).kind == CostPartKind::Reveal) {
        // The payer shows N cards of a type from their hand (the Reveal link, RevealValid$); nothing moves.
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return !part.selector.isEmpty();
    }
    if (classifyCostPart(part).kind == CostPartKind::TapType) {
        // The payer taps N untapped permanents of a type they control (Tap, CardChoices$).
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return !part.selector.isEmpty();
    }
    if (classifyCostPart(part).kind == CostPartKind::Sacrifice && isSourceSelector(part.selector)) {
        return true; // G9b: sacrifice the source itself; the payer must be its controller (see parse)
    }
    if (classifyCostPart(part).kind == CostPartKind::SubCounter) {
        return plainCounterType(part.selector) && part.description.isEmpty();
    }
    if (classifyCostPart(part).kind == CostPartKind::AddCounter) {
        // On the source (`CARDNAME`, or no third argument: Forge's default), or on another permanent of a type the
        // payer picks (`AddCounter<1/M1M1/Creature.YouCtrl/a creature you control>`, ChooseCard then PutCounter).
        if (!plainCounterType(part.selector)) {
            return false;
        }
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        return where.isEmpty() || where == QLatin1String("CARDNAME") || ValidSelector::parse(where).isSupported();
    }
    if (part.kind == QLatin1String("AddMana")) {
        // t8-318: Braid of Fire's cumulative upkeep "Add {R}": the payment puts the mana in the payer's pool.
        const ManaCost mana = ManaCost::parse(part.selector);
        return part.description.isEmpty() && mana.valid && !mana.shards.isEmpty();
    }
    if (part.kind == QLatin1String("ExileFromStack")) {
        // t8-319: `ExileFromStack<1/Card.Self>`: the resolving spell itself goes from the stack to exile.
        return part.amount == 1 && part.description.isEmpty() &&
               (part.selector == QLatin1String("Card.Self") || isSourceSelector(part.selector));
    }
    if (part.kind == QLatin1String("ExileFromTop")) {
        // t8-319: `ExileFromTop<1/Card>`: the top N cards of the payer's own library, any type.
        return part.description.isEmpty() && part.selector == QLatin1String("Card");
    }
    if (part.kind == QLatin1String("FlipCoin")) {
        // t8-319: `FlipCoin<1>`: the payer flips N coins; the flip is the whole payment.
        return part.selector.isEmpty() && part.description.isEmpty();
    }
    if (part.kind == QLatin1String("GainControl")) {
        // t8-319: `GainControl<1/Land.YouDontCtrl/land you don't control>`: the payer picks one permanent of the
        // type and takes control of it. One ChooseCard asks for it, so a larger count is not one choice.
        return part.amount == 1 && !part.selector.isEmpty() && ValidSelector::parse(part.selector).isSupported();
    }
    if (classifyCostPart(part).kind == CostPartKind::Behold) {
        // t8-318: behold one matching card from the payer's hand or a matching permanent they control (Elven
        // Passage: `Behold<1/Elf>`). One ChooseCard asks for it; several cards are not one choice.
        if (part.amount != 1 || part.selector.isEmpty()) {
            return false;
        }
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return true;
    }
    if (classifyCostPart(part).kind == CostPartKind::Discard &&
        (part.selector == QLatin1String("Hand") || part.selector == QLatin1String("Random"))) {
        return true;
    }
    if (classifyCostPart(part).kind != CostPartKind::Discard &&
        classifyCostPart(part).kind != CostPartKind::Sacrifice &&
        classifyCostPart(part).kind != CostPartKind::ReturnToHand &&
        classifyCostPart(part).kind != CostPartKind::ExileFromGrave &&
        classifyCostPart(part).kind != CostPartKind::Exile) {
        return false;
    }
    if ((classifyCostPart(part).kind == CostPartKind::ReturnToHand ||
         classifyCostPart(part).kind == CostPartKind::ExileFromGrave) &&
        isSourceSelector(part.selector)) {
        return true; // t5b-cost-trigger: return / exile the source itself
    }
    if (classifyCostPart(part).kind == CostPartKind::ReturnToHand && isTriggeredSourceSelector(part.selector)) {
        return true; // t5b-cost-trigger: the event's source object(s) go back to their owner's hand
    }
    if (part.selector.isEmpty() || part.targetsSelf()) {
        return false;
    }
    if (classifyCostPart(part).kind == CostPartKind::Exile &&
        (isSourceSelector(part.selector) || isTriggeredSourceSelector(part.selector))) {
        return false; // the source itself or the event's object stays manual
    }
    if (classifyCostPart(part).kind == CostPartKind::ReturnToHand ||
        classifyCostPart(part).kind == CostPartKind::ExileFromGrave ||
        classifyCostPart(part).kind == CostPartKind::Sacrifice || classifyCostPart(part).kind == CostPartKind::Exile) {
        // The cost words alternatives with `;`, a ChangeType$ or SacValid$ with `,`; every alternative must be one the
        // server reads (L1c: Sac<1/Artifact;Creature>).
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
                return false;
            }
        }
        return true;
    }
    // `Discard<1/Enchantment;Instant;Sorcery>`: alternatives with `;`, as for Sac and Return.
    for (const QString &each : part.selector.split(QLatin1Char(';'))) {
        if (each.isEmpty() || !ValidSelector::parse(each).isSupported()) {
            return false;
        }
    }
    return true;
}

/// L1c: a cost of only parts the one payer pays from their own resources: `Sac<N/V>` of their own cards (no source),
/// `Discard`, `PayLife`, `PayEnergy`, `Draw`, `Reveal` and L1d `DamageYou` (N may be an SVar, the source dealing that
/// damage to the payer). Their own cards and resources are named through paymentLinks(payerId), so a payer other than
/// the caster, chosen only once the targets are read or from every player, still pays only their own.
bool payerPaysOwnParts(const QList<CostPart> &parts)
{
    return !parts.isEmpty() && std::all_of(parts.cbegin(), parts.cend(), [](const CostPart &each) {
        if (each.kind == QLatin1String("DamageYou") || classifyCostPart(each).kind == CostPartKind::PayLife ||
            classifyCostPart(each).kind == CostPartKind::PayEnergy || each.kind == QLatin1String("Draw") ||
            classifyCostPart(each).kind == CostPartKind::Reveal ||
            classifyCostPart(each).kind == CostPartKind::Discard || classifyCostPart(each).kind == CostPartKind::Mill ||
            classifyCostPart(each).kind == CostPartKind::ExileFromHand ||
            each.kind == QLatin1String("PutCardToLibFromGrave") || each.kind == QLatin1String("PutCardToLibFromHand") ||
            each.kind == QLatin1String("LifeTotalHalfUp")) {
            return true;
        }
        if (UnlessSpec::isVariableAmount(each)) {
            return false;
        }
        // The payer's own cards are named through paymentLinks(payerId): a sacrifice, a return or an
        // exile from their graveyard.
        return (classifyCostPart(each).kind == CostPartKind::Sacrifice ||
                classifyCostPart(each).kind == CostPartKind::ReturnToHand ||
                classifyCostPart(each).kind == CostPartKind::ExileFromGrave ||
                classifyCostPart(each).kind == CostPartKind::Exile) &&
               !isSourceSelector(each.selector);
    });
}
} // namespace

std::optional<DefinedCostSource> definedCostSource(const QString &kind)
{
    static const QRegularExpression shape{QStringLiteral("^Defined(?:SA)?Cost_([A-Za-z]+)(?:_Minus([0-9]+))?$")};
    const QRegularExpressionMatch match = shape.match(kind);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    const QString word = match.captured(1);
    // Only the words the server can name a card by (Self, the chosen or remembered card, the triggering spell).
    if (word != QLatin1String("Self") && word != QLatin1String("ChosenCard") && word != QLatin1String("Remembered") &&
        word != QLatin1String("TriggeredSpellAbility")) {
        return std::nullopt;
    }
    DefinedCostSource source;
    source.defined = word;
    source.reduce = match.captured(2).toInt();
    return source;
}

bool isTriggeredSourceSelector(const QString &selector)
{
    const QString form = selector.startsWith(QLatin1String("Card.")) ? selector.mid(5) : selector;
    return DefinedSpec::parse(form).kind == DefinedSpec::TriggeredSource;
}

namespace
{
/// S3a1/t8-077: whether a part's payment link reads its amount, so paying it once per counter is the same link
/// with the amount multiplied. A kind that pays one fixed card, the source itself, or half a life total is not
/// repeatable and stays manual per counter. AddCounter on another permanent is a payment of its own per counter that
/// may pick a different permanent (#2772): paymentLinks() repeats its pick and PutCounter pair once per counter.
bool amountScalesPerCounter(const CostPart &part)
{
    const QString &kind = part.kind;
    const CostPartKind cls = classifyCostPart(part).kind;
    if (cls == CostPartKind::Sacrifice) {
        return !isSourceSelector(part.selector) && !isTriggeredSourceSelector(part.selector);
    }
    if (cls == CostPartKind::Discard) {
        return part.selector != QLatin1String("Hand");
    }
    if (kind == QLatin1String("GainControl")) {
        return true; // t8-319: each counter is its own pick of a permanent, repeated like AddCounter on another
    }
    if (cls == CostPartKind::AddCounter) {
        // t8-644: on another permanent each counter is its own pick: paymentLinks() repeats the ChooseCard and
        // PutCounter pair repeatPayments times, so the part's amount stays the per-counter one.
        return true;
    }
    if ((cls == CostPartKind::ReturnToHand || cls == CostPartKind::ExileFromGrave) &&
        (isSourceSelector(part.selector) || isTriggeredSourceSelector(part.selector))) {
        return false;
    }
    return kind != QLatin1String("ExileAnyGrave") && kind != QLatin1String("CollectEvidence") &&
           kind != QLatin1String("RemoveAnyCounter") && kind != QLatin1String("LifeTotalHalfUp") &&
           cls != CostPartKind::Behold && !definedCostSource(kind) && kind != QLatin1String("ExileFromStack") &&
           kind != QLatin1String("Mana");
}
} // namespace

UnlessSpec UnlessSpec::parse(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    UnlessSpec spec;
    if (!link.isValid() || !link.has(QStringLiteral("UnlessCost"))) {
        return spec;
    }
    spec.present = true;
    const QString costText = link.param(QStringLiteral("UnlessCost")).trimmed();
    static const QRegularExpression nameRegex{QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$")};
    if (svars) {
        static const QRegularExpression word(QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
        auto names = word.globalMatch(costText);
        while (names.hasNext()) {
            const QString name = names.next().captured();
            const QString body = svars->value(name);
            if (body.contains(QLatin1String("ChosenNumber"))) {
                spec.readsChosenNumber = true;
            }
            if (!spec.readsEarlierMemory && svars->contains(name)) {
                const CountExpr named = CountExpr::parseAmount(name, *svars);
                if (named.isSupported() && named.usesEarlierMemory()) {
                    spec.readsEarlierMemory = true;
                }
            }
        }
    }
    if (svars && nameRegex.match(costText).hasMatch() && svars->contains(costText)) {
        // UNLESS-VARIABLE-MANA: the amount is a count of generic mana, worked out when the unless is planned.
        const CountExpr expr = CountExpr::parseAmount(costText, *svars);
        if (expr.isSupported()) {
            spec.variable = true;
            spec.amountText = costText;
            spec.readsEarlierMemory = spec.readsEarlierMemory || expr.usesEarlierMemory();
            if (link.has(QStringLiteral("UnlessTriggerCost")) &&
                svars->value(costText).trimmed() == QLatin1String("Count$xPaid")) {
                spec.xText = costText; // G9c: a paid X the payer picks
            }
        } else {
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText + QLatin1Char(':') +
                                    (expr.unsupported.isEmpty() ? QStringLiteral("count") : expr.unsupported.first()));
        }
    } else if (const QRegularExpressionMatch waterbend = waterbendCost().match(costText);
               waterbend.hasMatch() && !link.has(QStringLiteral("UnlessTriggerCost")) &&
               !link.has(QStringLiteral("UnlessPerCounter")) && !link.has(QStringLiteral("UnlessSwitched")) &&
               link.param(QStringLiteral("UnlessPayer")).trimmed() == QLatin1String("You")) {
        // t8-1037: a literal generic Waterbend cost the caster pays from the resolving link. Any other link (Ward's
        // probe, a trigger's own cost, another payer) keeps the old refusal.
        spec.waterbend = waterbend.captured(1).toInt();
        spec.cost = Cost::parse(waterbend.captured(1));
    } else {
        spec.cost = Cost::parse(costText);
    }
    // t8-038: `Mana<...>` is mana, not an effect link: its shards are added to the mana part. A `\<count>` repeat is
    // multiplied out when the count is a literal; one named by an SVar (a CountExpr) needs the count at payment
    // time, which the mana path does not read yet, so that part stays and the whole cost stays manual.
    {
        QList<CostPart> kept;
        for (const CostPart &each : spec.cost.parts) {
            if (each.kind != QLatin1String("Mana")) {
                kept.append(each);
                continue;
            }
            const int open = each.raw.indexOf(QLatin1Char('<'));
            QString text = open > 0 ? each.raw.mid(open + 1, each.raw.size() - open - 2) : QString();
            int repeat = 1;
            const int separator = text.indexOf(QLatin1Char('\\'));
            if (separator >= 0) {
                const QString countName = text.mid(separator + 1).trimmed();
                text = text.left(separator);
                bool literal = false;
                repeat = svars && svars->contains(countName) ? svars->value(countName).trimmed().toInt(&literal) : 0;
                // t8-721: the count the payer announces (`Announce$ NumTimes`, read as the paid X): the unit cost
                // is kept once and the server multiplies it by the announced count.
                if (!literal && link.has(QStringLiteral("UnlessTriggerCost")) &&
                    link.param(QStringLiteral("Announce")).trimmed() == countName && svars &&
                    svars->value(countName).trimmed() == QLatin1String("Count$xPaid") && !spec.manaTimes) {
                    bool maxOk = true;
                    const QString maxText = link.param(QStringLiteral("AnnounceMax")).trimmed();
                    spec.timesMax = maxText.isEmpty() ? -1 : maxText.toInt(&maxOk);
                    if (maxOk && spec.timesMax != 0) {
                        spec.manaTimes = true;
                        repeat = 1;
                        literal = true;
                    }
                }
                if (!literal) {
                    kept.append(each); // the count is an SVar the parse can't turn into a number
                    continue;
                }
            }
            const ManaCost mana = ManaCost::parse(text);
            if (mana.shards.isEmpty() || !mana.valid) {
                kept.append(each);
                continue;
            }
            for (int i = 0; i < repeat; ++i) {
                spec.cost.mana.shards.append(mana.shards);
            }
        }
        spec.cost.parts = kept;
    }
    // UNLESS-COSTS: or one non-mana part and nothing else, paid through paymentLink(). G9b: a trigger's own
    // `Mandatory <part>` is the same part, paid without a question when the payer can.
    Cost partCost = spec.cost;
    for (CostPart &each : partCost.parts) {
        each.selector = normalizedCostSelector(each.selector); // `card` and `Card` are the same type
    }
    // t8-317: a bare-word part the shared table knows (LifeTotalHalfUp) is a cost part, not an unknown token. The
    // `Mandatory` word stays an unknown token until the check below reads it.
    for (const CostPart &each : std::as_const(partCost.parts)) {
        if (each.raw == each.kind && (costPartKind(each.kind) || definedCostSource(each.kind))) {
            partCost.unknownTokens.removeAll(each.raw);
        }
    }
    const bool mandatoryWord = partCost.unknownTokens.contains(QStringLiteral("Mandatory"));
    // L1b: an energy cost on any link may say `Mandatory` too: it is paid without a question when the payer has it.
    QList<CostPart> realParts = partCost.parts;
    realParts.removeIf([](const CostPart &each) { return each.raw == QLatin1String("Mandatory"); });
    const bool energyOnly =
        realParts.size() == 1 && classifyCostPart(realParts.first()).kind == CostPartKind::PayEnergy &&
        partCost.mana.isEmpty() && partCost.unknownTokens == QStringList{QStringLiteral("Mandatory")};
    // t8-317: `Mandatory <part>` on a lone payable part is paid without a question too (Egon, God of Death:
    // `Mandatory ExileFromGrave<2/Card>`); the server already skips the pay question for a Mandatory part it can pay.
    const bool lonePayablePart = realParts.size() == 1 && partCost.mana.isEmpty() &&
                                 partCost.unknownTokens == QStringList{QStringLiteral("Mandatory")} &&
                                 payablePart(realParts.first(), svars);
    if (mandatoryWord && (link.has(QStringLiteral("UnlessTriggerCost")) || energyOnly || lonePayablePart)) {
        partCost.unknownTokens.removeAll(QStringLiteral("Mandatory"));
        partCost.parts.removeIf([](const CostPart &each) { return each.raw == QLatin1String("Mandatory"); });
    }
    // G9c: mana plus parts, or several parts, are one cost: one question, every piece paid or none. Each part reads
    // its own resource, so two parts that could pick the same card (Sac with Return) or the same pool (two PayLife)
    // stay manual. A part's amount may be an SVar (see payablePart).
    const bool manaWithParts = !partCost.mana.isEmpty() && !partCost.mana.noCost;
    const bool ownTriggerCost = link.has(QStringLiteral("UnlessTriggerCost"));
    // t6-cost-trigger: a trigger's own `Cost$ X R` is a paid X the payer announces (`SVar:X:Count$xPaid`); the mana
    // is priced with it once the payer has chosen it. An X the card reads from elsewhere (its power) stays manual.
    const bool xReadable = ownTriggerCost && partCost.parts.isEmpty() && partCost.mana.xCount() > 0 && svars &&
                           svars->value(QStringLiteral("X")).trimmed() == QLatin1String("Count$xPaid");
    const bool wholeCost =
        !spec.variable && spec.unsupported.isEmpty() && !partCost.empty && !partCost.tap && !partCost.untap &&
        !partCost.parts.isEmpty() && partCost.unknownTokens.isEmpty() &&
        (partCost.mana.isEmpty() || (manaWithParts && partCost.mana.valid && partCost.mana.xCount() == 0));
    bool partsPayable = wholeCost;
    QStringList kinds;
    int pickers = 0;
    for (const CostPart &each : partCost.parts) {
        partsPayable = partsPayable && payablePart(each, svars) && !kinds.contains(each.kind);
        kinds.append(each.kind);
        pickers += classifyCostPart(each).kind == CostPartKind::Sacrifice ||
                           classifyCostPart(each).kind == CostPartKind::ReturnToHand ||
                           classifyCostPart(each).kind == CostPartKind::Exile || each.kind == QLatin1String("Blight")
                       ? 1
                       : 0;
    }
    const bool several = partCost.parts.size() > 1 || manaWithParts;
    // t5b-cost-unless: one non-mana part plus mana (`1 PayLife<1>`, `B PayLife<1>`, `Sac<1/CARDNAME> 2 G G`) is one
    // whole cost like a trigger's own, since the server pays the mana and the part's link together.
    const bool manaWithOnePart = manaWithParts && partCost.parts.size() == 1;
    // t8-319: "exile this spell and four more copies from your graveyard" is one whole cost of literal parts the
    // server pays together, though the link is not a trigger's own (Dragon's Approach): the spell's own exile is the
    // second part, and only that one pairs with a graveyard pick.
    const bool spellExile = std::any_of(partCost.parts.cbegin(), partCost.parts.cend(), [](const CostPart &each) {
        return each.kind == QLatin1String("ExileFromStack");
    });
    QString freeX;
    for (const CostPart &each : partCost.parts) {
        // L1b: a lone energy part on an ordinary link may name an SVar amount the server works out (`PayEnergy<X>`,
        // a chosen or counted number); a paid X is only asked for a trigger's own cost.
        const bool freeAmount = UnlessSpec::isVariableAmount(each) && svars &&
                                svars->value(each.amountText).trimmed() == QLatin1String("Count$xPaid");
        const bool energyAmount =
            !several &&
            (classifyCostPart(each).kind == CostPartKind::PayEnergy || each.kind == QLatin1String("DamageYou")) &&
            !freeAmount; // L1d: `DamageYou<X>` reads its amount the same way
        if (!ownTriggerCost && (((several && !manaWithOnePart && !spellExile) || freeAmount) && !energyAmount)) {
            partsPayable = false; // only a trigger's own cost is asked as one whole cost (G9c)
        }
        if (freeAmount) {
            if (!freeX.isEmpty() && freeX != each.amountText) {
                partsPayable = false; // two different paid X's can't be told apart: stays manual
            }
            freeX = each.amountText;
        }
    }
    if (partsPayable && pickers <= 1 && !(several && mandatoryWord)) {
        spec.hasPart = true;
        spec.part = partCost.parts.first();
        spec.extraParts = partCost.parts.mid(1);
        spec.hasMana = manaWithParts;
        spec.mandatory = mandatoryWord;
        spec.xText = freeX;
        if (manaWithParts) {
            spec.cost = partCost;
            spec.cost.parts.clear();
            spec.cost.unknownTokens.clear();
        }
    }
    // Mana only: no tap, no life, sacrifice or discard parts. t6-cost-trigger: an X shard is fine when the trigger's
    // own cost can read it (xReadable); any other unpayable shard or part still refuses the whole cost.
    QStringList manaReasons = spec.cost.unsupportedReasons();
    if (xReadable) {
        settle(manaReasons, RefusalReason::fromLegacy(QStringLiteral("cost:X")));
    }
    if (!spec.hasPart && !spec.variable && spec.unsupported.isEmpty() &&
        (spec.cost.empty || spec.cost.mana.isEmpty() || spec.cost.mana.noCost || spec.cost.tap || spec.cost.untap ||
         !spec.cost.parts.isEmpty() || !spec.cost.unknownTokens.isEmpty() || !manaReasons.isEmpty())) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    if (spec.manaTimes && (spec.hasPart || !spec.unsupported.isEmpty() || !partCost.parts.isEmpty())) {
        // only a lone mana repeat is announced; beside any other part the unit cost would be paid once, so refuse
        spec.manaTimes = false;
        spec.xText.clear();
        if (spec.unsupported.isEmpty()) {
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
    }
    if (spec.manaTimes) {
        spec.xText = QStringLiteral("X"); // the payer announces the count (see isFreeX in the resolver)
    }
    if (xReadable && !spec.hasPart && spec.unsupported.isEmpty()) {
        spec.manaX = true;
        spec.xText = QStringLiteral("X"); // the payer announces the X (see isFreeX in the resolver)
    }
    // "Counter target spell unless its controller pays": Forge's Counter defaults the payer to the target's controller.
    const QString fallback =
        link.api == QLatin1String("Counter") ? QStringLiteral("TargetedController") : QStringLiteral("You");
    QString payer = link.param(QStringLiteral("UnlessPayer"), fallback).trimmed();
    // S3a1: Forge's other spellings of payers the server already reads. `ThisTargetedController` and
    // `TargetedOrController` are the link's own target's controller (or the targeted player); `DefendingPlayer` is the
    // attacked player of an attack trigger.
    if (payer == QLatin1String("ThisTargetedController") || payer == QLatin1String("TargetedOrController") ||
        payer == QLatin1String("ParentTarget")) {
        // ParentTarget is the chain's latest target: a targeted player, or a targeted card's controller.
        payer = QStringLiteral("TargetedController");
    } else if (payer == QLatin1String("Player.targetedBy")) {
        // The link's targeted player, read once targets are known (Kuroki, Thief of Talents).
        payer = QStringLiteral("Targeted");
    } else if (payer == QLatin1String("DefendingPlayer")) {
        payer = QStringLiteral("TriggeredDefendingPlayer");
    } else if (payer == QLatin1String("TriggeredSourceSAController")) {
        // The triggering spell ability's controller is the controller of its source, which the trigger records.
        payer = QStringLiteral("TriggeredSourceController");
    }
    spec.payerText = payer;
    const QList<CostPart> everyPart = spec.allParts();
    // t5b-cost-unless: a Draw<N/Player.X> cost draws for X, and the server checks and pays it against that player's
    // library. Player.Activator is the caster (named You); the trigger's forms must be the payer the server asks.
    for (const CostPart &each : everyPart) {
        if (each.kind != QLatin1String("Draw") || each.selector.isEmpty() || each.selector == QLatin1String("You")) {
            continue;
        }
        const PlayerSpec drawsTo = PlayerSpec::parse(each.selector);
        const PlayerSpec whoPays = PlayerSpec::parse(payer);
        const bool same =
            each.selector == QLatin1String("Player.Activator") ||
            (drawsTo.kind != PlayerSpec::Kind::Unsupported && drawsTo.kind == whoPays.kind) ||
            (each.selector == QLatin1String("Player.TriggeredPlayer") && payer == QLatin1String("TriggeredPlayer")) ||
            (each.selector == QLatin1String("Player.TriggeredTarget") && payer == QLatin1String("TriggeredTarget"));
        if (!same) {
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
            break;
        }
    }
    const bool sacksSource = std::any_of(everyPart.cbegin(), everyPart.cend(), [](const CostPart &each) {
        return classifyCostPart(each).kind == CostPartKind::Sacrifice && isSourceSelector(each.selector);
    });
    // t5b-cost-trigger: a return / graveyard exile of the source is also the controller's to pay.
    const bool movesSource = std::any_of(everyPart.cbegin(), everyPart.cend(), [](const CostPart &each) {
        return (classifyCostPart(each).kind == CostPartKind::ReturnToHand ||
                classifyCostPart(each).kind == CostPartKind::ExileFromGrave) &&
               isSourceSelector(each.selector);
    });
    const bool picksOppExile = std::any_of(everyPart.cbegin(), everyPart.cend(), [](const CostPart &each) {
        return each.kind == QLatin1String("ExiledMoveToGrave");
    });
    // t8-319: the coin flip is planned and rolled in the link that asks the question, so only the caster pays it.
    const bool flipsCoin = std::any_of(everyPart.cbegin(), everyPart.cend(),
                                       [](const CostPart &each) { return each.kind == QLatin1String("FlipCoin"); });
    if (flipsCoin && payer != QLatin1String("You")) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    // t8-320: a trigger's own player is the controller of the permanent it is on (Town-Razer Tyrant's granted upkeep
    // trigger: `Sac<1/CARDNAME>` paid by TriggeredPlayer). The server pays a source sacrifice only while the source
    // is on the payer's battlefield (unlessOnePartPayable), so another player can never sacrifice it.
    const bool controllerPays = payer == QLatin1String("TriggeredPlayer") && sacksSource && !movesSource &&
                                !picksOppExile && everyPart.size() == 1;
    if ((sacksSource || movesSource || picksOppExile) && payer != QLatin1String("You") && !controllerPays) {
        spec.unsupported.append(QStringLiteral("unless:cost:") +
                                costText); // only the source's controller sacrifices it
    }
    // t8-763: the pick among several trigger sources is only run for a trigger's own cost.
    const bool picksSource = std::any_of(everyPart.cbegin(), everyPart.cend(), [](const CostPart &each) {
        return classifyCostPart(each).kind == CostPartKind::Sacrifice && isTriggeredSourceSelector(each.selector) &&
               isTriggeredSourceList(each.selector);
    });
    if (picksSource && !link.has(QStringLiteral("UnlessTriggerCost"))) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    // t8-838: forage is paid only as the controller's own trigger cost, where the server asks which payment.
    const bool foragesCost = std::any_of(everyPart.cbegin(), everyPart.cend(),
                                         [](const CostPart &each) { return each.kind == QLatin1String("Forage"); });
    if (foragesCost &&
        (!link.has(QStringLiteral("UnlessTriggerCost")) || payer != QLatin1String("You") || everyPart.size() != 1)) {
        spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
    }
    if (payer == QLatin1String("You")) {
        spec.payer = Payer::You;
    } else if (payer == QLatin1String("TargetedController") || payer == QLatin1String("Targeted")) {
        // `Targeted` is the link's targeted player (or a targeted card's controller): the same reading.
        spec.payer = Payer::Targeted; // read from the link's own target once targets are known (needs ValidTgts$)
        if (spec.hasPart && !payerPaysOwnParts(everyPart)) {
            // UNLESS-COSTS: the targeted payer is asked after the links are planned; mana and the parts they pay
            // from their own resources are paid there, any other part stays manual.
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
    } else if (payer == QLatin1String("TriggeredCardController") || payer == QLatin1String("TriggeredPlayer")) {
        spec.payer = Payer::Triggering;
    } else if (payer == QLatin1String("TriggeredActivator")) {
        spec.payer = Payer::Triggering; // the SpellCast event's player is the caster; checkAbilityLink gates the scope
        spec.activator = true;
    } else if (payer == QLatin1String("Player")) {
        spec.payer = Payer::Any;
        if (spec.hasPart && !payerPaysOwnParts(everyPart)) {
            // Only a literal mana cost (or the parts each player pays from their own resources) is asked of every
            // player in turn.
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
        // CR 608.2b: the server asks (and charges) a variable X before it reads the link's targets, so a targeted
        // link whose spell fizzles would still take the mana. Refused until the question follows the target check.
        if (spec.variable && link.has(QStringLiteral("ValidTgts"))) {
            spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
        }
    } else if (isDefinedPayer(payer)) {
        spec.payer = Payer::Defined;
    } else {
        spec.unsupported.append(QStringLiteral("unless:payer:") + payer);
    }
    // AddCounter on another permanent asks the payer to pick cards; its ChooseCard link is written as You, so only
    // ask when the payer is the caster. t8-317: the same for the parts whose payment starts with a ChooseCard /
    // ChoosePlayer prompt (RemoveAnyCounter from a permanent, GainLife for an opponent,
    // PutCardToLibFromSameGrave's graveyard). tapXType is paid by the payer too: its Tap link names the payer
    // (Defined$), and the handler asks that player.
    if (spec.hasPart && spec.payer != Payer::You) {
        for (const CostPart &each : everyPart) {
            const QString where = each.description.section(QLatin1Char('/'), 0, 0);
            const bool otherPermanent = classifyCostPart(each).kind == CostPartKind::AddCounter && !where.isEmpty() &&
                                        where != QLatin1String("CARDNAME");
            const bool picksAtPayment =
                (each.kind == QLatin1String("RemoveAnyCounter") && !where.isEmpty() && !isSourceSelector(where)) ||
                classifyCostPart(each).kind == CostPartKind::GainLife ||
                each.kind == QLatin1String("PutCardToLibFromSameGrave");
            // t8-318: an AddCounter on another permanent is paid by the trigger's player too, since its ChooseCard
            // link names that payer (`Defined$ TriggeredCardController`).
            const bool addCounterByTriggerPlayer = otherPermanent && spec.payer == Payer::Triggering;
            // "Opponent" is read against the caster, so an opponent-permanent pick is only right for the caster.
            const bool opponentPick = otherPermanent && where.contains(QLatin1String("OppCtrl"));
            if ((otherPermanent && !addCounterByTriggerPlayer) || opponentPick || picksAtPayment) {
                spec.unsupported.append(QStringLiteral("unless:cost:") + costText);
                break;
            }
        }
    }
    if (link.has(QStringLiteral("UnlessSwitched"))) {
        const QString switched = link.param(QStringLiteral("UnlessSwitched")).trimmed();
        if (switched == QLatin1String("True")) {
            spec.switched = true;
        } else if (switched != QLatin1String("False")) {
            spec.unsupported.append(QStringLiteral("unless:switched:") + switched);
        }
    }
    if (link.has(QStringLiteral("UnlessResolveSubs"))) {
        const QString subs = link.param(QStringLiteral("UnlessResolveSubs")).trimmed();
        if (subs == QLatin1String("WhenPaid")) {
            spec.resolveSubs = SubsRun::WhenPaid;
        } else if (subs == QLatin1String("WhenNotPaid")) {
            spec.resolveSubs = SubsRun::WhenNotPaid;
        } else if (subs != QLatin1String("Always")) {
            spec.unsupported.append(QStringLiteral("unless:resolve-subs:") + subs);
        }
    }
    spec.stopsChain = link.has(QStringLiteral("UnlessTriggerCost"));
    if (link.has(QStringLiteral("UnlessPerCounter"))) {
        spec.perCounter = link.param(QStringLiteral("UnlessPerCounter")).trimmed();
        // S3a1: a cost per counter (`Cumulative upkeep: PayLife<N>`) is one part owed once per counter. t8-317:
        // the parts whose amount scales the same way (an opponent gains N life, N cards from one graveyard). t8-318:
        // an AddMana cost adds its mana once per counter.
        const bool scalablePerCounter = spec.hasPart && amountScalesPerCounter(spec.part) &&
                                        spec.extraParts.isEmpty() && !spec.variable &&
                                        !UnlessSpec::isVariableAmount(spec.part);
        if (spec.perCounter.isEmpty() || spec.variable || (spec.hasPart && !scalablePerCounter) ||
            spec.payer != Payer::You || spec.switched) {
            spec.unsupported.append(QStringLiteral("unless:per-counter"));
        }
    }
    for (const CostPart &each : spec.allParts()) {
        const std::optional<DefinedCostSource> priced = definedCostSource(each.kind);
        spec.pricesEarlierCard = spec.pricesEarlierCard || (priced && (priced->defined == QLatin1String("ChosenCard") ||
                                                                       priced->defined == QLatin1String("Remembered")));
    }
    return spec;
}

namespace
{
ScriptAbility linkOf(const CostPart &part, const QString &payerText)
{
    const QString who = payerText.isEmpty() ? QStringLiteral("You") : payerText;
    const QString amount = QString::number(part.amount);
    QString text;
    if (classifyCostPart(part).kind == CostPartKind::PayLife) {
        // Paying life is losing it (rule 119.4): the LoseLife link, so life-loss triggers see it.
        text = QStringLiteral("DB$ LoseLife | Defined$ %1 | LifeAmount$ %2").arg(who, amount);
    } else if (part.kind == QLatin1String("LifeTotalHalfUp")) {
        // t8-317: half the payer's life, rounded up; the amount was worked out when the cost was planned.
        text = QStringLiteral("DB$ LoseLife | Defined$ %1 | LifeAmount$ %2").arg(who, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::GainLife) {
        // t8-317: the opponent the payer picked gains the life (Wall of Shards).
        text = QStringLiteral("DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ %1").arg(amount);
    } else if (part.kind == QLatin1String("DamageYou")) {
        text = QStringLiteral("DB$ DealDamage | Defined$ %1 | NumDmg$ %2").arg(who, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::PayEnergy) {
        // G9b: the PutCounter handler's player form, Subtract$ True taking the counters off.
        text = QStringLiteral("DB$ PutCounter | Defined$ %1 | CounterType$ ENERGY | CounterNum$ %2 | Subtract$ True")
                   .arg(who, amount);
    } else if (part.kind == QLatin1String("Blight")) {
        text = QStringLiteral("DB$ Blight | Defined$ %1 | Num$ %2").arg(who, amount);
    } else if (part.kind == QLatin1String("ExileAnyGrave")) {
        // The event card in the graveyard it moved to; the trigger gate keeps this to a card that stayed there.
        text = QStringLiteral("DB$ ChangeZone | Defined$ TriggeredNewCard | Origin$ Graveyard | Destination$ Exile");
    } else if (part.kind == QLatin1String("CollectEvidence")) {
        // The payer exiles graveyard cards of any number whose mana values total at least N (CR 701.59).
        text =
            QStringLiteral("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | Mandatory$ True | "
                           "AnyNumber$ True | ChangeType$ Card | MinTotalCMC$ %1 | DefinedPlayer$ %2")
                .arg(amount, who);
    } else if (part.kind == QLatin1String("ExiledMoveToGrave")) {
        // The payer picks exactly N cards across the opponents' exile (Mandatory$ keeps the pick from being short).
        text =
            QStringLiteral("DB$ ChangeZone | Origin$ Exile | Destination$ Graveyard | Hidden$ True | Mandatory$ True | "
                           "ChangeType$ %2 | ChangeNum$ %1")
                .arg(amount, part.selector);
    } else if (classifyCostPart(part).kind == CostPartKind::ExileFromHand) {
        // t5b-cost-trigger: the payer exiles N cards of a type from their own hand (`All` is any card).
        QString valid = part.selector;
        valid.replace(QLatin1Char(';'), QLatin1Char(','));
        if (valid == QLatin1String("All")) {
            valid = QStringLiteral("Card");
        }
        text = QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Hidden$ True | Mandatory$ True | "
                              "ChangeType$ %1 | ChangeNum$ %2 | DefinedPlayer$ %3")
                   .arg(valid, amount, who);
    } else if (part.kind == QLatin1String("PutCardToLibFromGrave") ||
               part.kind == QLatin1String("PutCardToLibFromHand")) {
        // t5b-cost-trigger: put N cards of a type from the payer's graveyard at the given library position.
        // t5b-cost-unless: the same from their hand (`PutCardToLibFromHand<1/0/Card>`).
        const bool fromHand = part.kind == QLatin1String("PutCardToLibFromHand");
        QString type = part.description;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        text =
            QStringLiteral("DB$ ChangeZone | Origin$ %1 | Destination$ Library | LibraryPosition$ %2 | "
                           "ChangeType$ %3 | ChangeNum$ %4 | DefinedPlayer$ %5 | Hidden$ True | Mandatory$ True")
                .arg(fromHand ? QStringLiteral("Hand") : QStringLiteral("Graveyard"), part.selector, type, amount, who);
    } else if (part.kind == QLatin1String("PutCardToLibFromSameGrave")) {
        // t8-317: N cards of a type from the graveyard the payer picked (a ChoosePlayer link comes first), at the
        // given library position (Jotun Grunt: bottom, -1).
        QString type = part.description;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral("DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | LibraryPosition$ %1 | "
                              "ChangeType$ %2 | ChangeNum$ %3 | DefinedPlayer$ ChosenPlayer | Hidden$ True | "
                              "Mandatory$ True")
                   .arg(part.selector, type, amount);
    } else if (part.kind == QLatin1String("RemoveAnyCounter")) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || isSourceSelector(where)) {
            // t5b-cost-trigger: one counter of any type off the source.
            text = QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1");
        } else {
            // t8-317: the payer picks a permanent they control that has a counter; the RemoveCounter link
            // paymentLinks() adds takes one off the chosen one.
            const QString own = where.contains(QLatin1String("YouCtrl")) ? where : where + QStringLiteral(".YouCtrl");
            text = QStringLiteral("DB$ ChooseCard | Defined$ %1 | Choices$ %2+HasCounters | ControlledByPlayer$ "
                                  "Chooser | Mandatory$ True | RememberChosen$ True | ChoiceTitle$ Choose a "
                                  "permanent with a counter")
                       .arg(who, own);
        }
    } else if (part.kind == QLatin1String("Draw")) {
        // t5b-cost-unless: the player the cost names draws; `Player.Activator` is the activator, the caster.
        QString draws = who;
        if (part.selector == QLatin1String("Player.Activator")) {
            draws = QStringLiteral("You");
        } else if (part.selector == QLatin1String("Player.TriggeredPlayer")) {
            draws = QStringLiteral("TriggeredPlayer");
        } else if (part.selector == QLatin1String("Player.TriggeredTarget")) {
            draws = QStringLiteral("TriggeredTarget");
        }
        text = QStringLiteral("DB$ Draw | Defined$ %1 | NumCards$ %2").arg(draws, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::Mill) {
        text = QStringLiteral("DB$ Mill | Defined$ %1 | NumCards$ %2").arg(who, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::Reveal) {
        // The payer shows N cards of the type from their hand; nothing moves, so there is nothing to undo.
        QString valid = part.selector;
        valid.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral("DB$ Reveal | Defined$ %1 | RevealValid$ %2 | NumCards$ %3 | PayerIsYou$ True")
                   .arg(who, valid, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::TapType) {
        // N untapped permanents of the type, picked by the link's Defined player (the payer; the caster when
        // there is none). Each alternative is narrowed to that player's own permanents.
        QStringList alternatives;
        for (const QString &each : part.selector.split(QLatin1Char(';'))) {
            alternatives.append(each.contains(QLatin1String("YouCtrl")) ? each : each + QStringLiteral(".YouCtrl"));
        }
        text = QStringLiteral("DB$ Tap | Defined$ %1 | CardChoices$ %2 | AnyNumber$ True | ChoiceAmount$ %3 | "
                              "ChoiceExactly$ True | ChoicePrompt$ Tap %3 permanent(s)")
                   .arg(who, alternatives.join(QLatin1Char(',')), amount);
    } else if (classifyCostPart(part).kind == CostPartKind::Sacrifice && isSourceSelector(part.selector)) {
        text = QStringLiteral("DB$ Sacrifice | Defined$ Self");
    } else if (classifyCostPart(part).kind == CostPartKind::Sacrifice && isTriggeredSourceSelector(part.selector)) {
        // t5b-cost-trigger: "sacrifice that creature": the object the trigger event names.
        QString defined = part.selector;
        if (defined.startsWith(QLatin1String("Card."))) {
            defined = defined.mid(5);
        }
        // t8-763: `Amount$` beside a plural source list makes the Sacrifice arm ask which one is paid.
        text = QStringLiteral("DB$ Sacrifice | Defined$ %1%2 | SacValid$ Permanent")
                   .arg(defined, isTriggeredSourceList(part.selector) ? QStringLiteral(" | Amount$ 1") : QString());
    } else if (classifyCostPart(part).kind == CostPartKind::Sacrifice) {
        QString valid = part.selector;
        valid.replace(QLatin1Char(';'), QLatin1Char(','));
        // CR 118.3: "you" in a cost is the payer, so `Sac<1/Creature.YouCtrl>` names the payer's own creature even when
        // the payer is not the link's controller (PayerIsYou$).
        text = QStringLiteral("DB$ Sacrifice | Defined$ %1 | Amount$ %2 | SacValid$ %3 | PayerIsYou$ True")
                   .arg(who, amount, valid);
    } else if (classifyCostPart(part).kind == CostPartKind::SubCounter) {
        text = QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ %1 | CounterNum$ %2")
                   .arg(part.selector, amount);
    } else if (classifyCostPart(part).kind == CostPartKind::AddCounter) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || where == QLatin1String("CARDNAME")) {
            text = QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ %1 | CounterNum$ %2")
                       .arg(part.selector, amount);
        } else {
            // Another permanent of that type: the payer picks one (ChooseCard remembers it), and paymentLinks()
            // puts the counters on it with PutCounter.
            const QString words = part.description.section(QLatin1Char('/'), 1);
            QString choices = where;
            if (who != QLatin1String("You")) {
                // t8-318: the ChooseCard facts mark "You" as the caster, while the pool is the chooser's own cards
                // (ControlledByPlayer$ Chooser). A YouCtrl filter would exclude them for any other payer.
                choices.remove(QLatin1String(".YouCtrl"));
            }
            // An opponent's permanent (`Creature.OppCtrl`, Sheltering Ancient) is not in the chooser's own pool: the
            // selector alone narrows the battlefield, "opponent" read against the caster, who is the payer here.
            const QString pool =
                where.contains(QLatin1String("OppCtrl")) ? QString() : QStringLiteral(" | ControlledByPlayer$ Chooser");
            text = QStringLiteral("DB$ ChooseCard | Defined$ %1 | Choices$ %2%4 | "
                                  "Mandatory$ True | RememberChosen$ True | ChoiceTitle$ Choose %3")
                       .arg(who, choices, words.isEmpty() ? where : words, pool);
        }
    } else if (part.kind == QLatin1String("AddMana")) {
        // t8-318: paying is adding the mana (Braid of Fire's cumulative upkeep), so the payment gives it to the payer.
        text = QStringLiteral("DB$ Mana | Produced$ %1 | Amount$ %2").arg(part.selector, amount);
        if (who != QLatin1String("You")) {
            text += QStringLiteral(" | Defined$ %1").arg(who);
        }
    } else if (classifyCostPart(part).kind == CostPartKind::Behold) {
        // t8-318: one matching card from the payer's hand or one matching permanent they control.
        QString valid = part.selector;
        valid.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral("DB$ ChooseCard | Defined$ %1 | Choices$ %2 | ChoiceZone$ Hand,Battlefield | "
                              "ControlledByPlayer$ Chooser | Mandatory$ True | ChoiceTitle$ Behold %2")
                   .arg(who, valid);
    } else if (part.kind == QLatin1String("ExileFromStack")) {
        // t8-319: the resolving spell moves itself from the stack to exile (the own-spell move).
        text = QStringLiteral("DB$ ChangeZone | Origin$ Stack | Defined$ Self | Destination$ Exile");
    } else if (part.kind == QLatin1String("ExileFromTop")) {
        // t8-319: the top N cards of the payer's library go to exile, none picked.
        text = QStringLiteral("DB$ Dig | Defined$ %1 | DigNum$ %2 | ChangeNum$ All | DestinationZone$ Exile")
                   .arg(who, amount);
    } else if (part.kind == QLatin1String("FlipCoin")) {
        text = QStringLiteral("DB$ FlipCoin | Amount$ %1").arg(amount);
    } else if (part.kind == QLatin1String("GainControl")) {
        // t8-319: the payer picks the permanent (ChooseCard remembers it); paymentLinks() adds the GainControl link.
        const QString words = part.description;
        text = QStringLiteral("DB$ ChooseCard | Defined$ %1 | Choices$ %2 | Mandatory$ True | RememberChosen$ True | "
                              "ChoiceTitle$ Choose %3")
                   .arg(who, part.selector, words.isEmpty() ? part.selector : words);
    } else if (definedCostSource(part.kind)) {
        // t8-318: the source's own mana cost is paid from the pool, so there is no effect link to run.
        return ScriptAbility();
    } else if (classifyCostPart(part).kind == CostPartKind::ReturnToHand && isTriggeredSourceSelector(part.selector)) {
        // t5b-cost-trigger: return the object(s) the trigger event names to hand.
        QString defined = part.selector;
        if (defined.startsWith(QLatin1String("Card."))) {
            defined = defined.mid(5);
        }
        text = QStringLiteral("DB$ ChangeZone | Defined$ %1 | Origin$ Battlefield | Destination$ Hand").arg(defined);
    } else if ((classifyCostPart(part).kind == CostPartKind::ReturnToHand ||
                classifyCostPart(part).kind == CostPartKind::ExileFromGrave) &&
               isSourceSelector(part.selector)) {
        // t5b-cost-trigger: the source itself goes back to hand or from the graveyard to exile.
        const bool back = classifyCostPart(part).kind == CostPartKind::ReturnToHand;
        text = QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ %1 | Destination$ %2")
                   .arg(back ? QStringLiteral("Battlefield") : QStringLiteral("Graveyard"),
                        back ? QStringLiteral("Hand") : QStringLiteral("Exile"));
    } else if (classifyCostPart(part).kind == CostPartKind::ReturnToHand ||
               classifyCostPart(part).kind == CostPartKind::ExileFromGrave ||
               classifyCostPart(part).kind == CostPartKind::Exile) {
        // The payer picks exactly N of their own cards (Mandatory$ keeps the pick from being short).
        const bool back = classifyCostPart(part).kind == CostPartKind::ReturnToHand;
        const bool fromBattlefield = back || classifyCostPart(part).kind == CostPartKind::Exile;
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral("DB$ ChangeZone | Origin$ %1 | Destination$ %2 | Hidden$ True | Mandatory$ True | "
                              "ChangeType$ %3 | ChangeNum$ %4 | DefinedPlayer$ %5")
                   .arg(fromBattlefield ? QStringLiteral("Battlefield") : QStringLiteral("Graveyard"),
                        back ? QStringLiteral("Hand") : QStringLiteral("Exile"), type, amount, who);
    } else if (part.selector == QLatin1String("Hand")) {
        text = QStringLiteral("DB$ Discard | Defined$ %1 | Mode$ Hand").arg(who);
    } else if (part.selector == QLatin1String("Random")) {
        text = QStringLiteral("DB$ Discard | Defined$ %1 | NumCards$ %2 | Mode$ Random").arg(who, amount);
    } else {
        QString valid = part.selector;
        valid.replace(QLatin1Char(';'), QLatin1Char(','));
        text = QStringLiteral(
                   "DB$ Discard | Defined$ %1 | NumCards$ %2 | Mode$ TgtChoose | DiscardValid$ %3 | PayerIsYou$ True")
                   .arg(who, amount, valid);
    }
    return ScriptAbility::parse(text);
}
} // namespace

bool UnlessSpec::isVariableAmount(const CostPart &part)
{
    return !part.amountText.isEmpty() && part.amountText != QString::number(part.amount);
}

QList<CostPart> UnlessSpec::allParts() const
{
    if (!hasPart) {
        return {};
    }
    return QList<CostPart>{part} + extraParts;
}

ScriptAbility UnlessSpec::paymentLink() const
{
    return hasPart ? linkOf(part, payerText) : ScriptAbility();
}

bool UnlessSpec::hasForage() const
{
    const QList<CostPart> parts = allParts();
    return std::any_of(parts.cbegin(), parts.cend(),
                       [](const CostPart &each) { return each.kind == QLatin1String("Forage"); });
}

QList<ScriptAbility> UnlessSpec::paymentLinks(int payerId, ForageChoice forage) const
{
    QList<ScriptAbility> links;
    const QString who =
        payerId >= 0 ? QStringLiteral("%1:%2").arg(QLatin1String(kRememberedPlayer)).arg(payerId) : payerText;
    for (const CostPart &written : allParts()) {
        // t8-838: forage is one of its two payments, the payer's pick: sacrifice a Food, or exile three graveyard
        // cards.
        CostPart each = written;
        if (written.kind == QLatin1String("Forage")) {
            const bool exile = forage == ForageChoice::ExileThree;
            each.kind = exile ? QStringLiteral("ExileFromGrave") : QStringLiteral("Sac");
            each.selector = exile ? QStringLiteral("Card") : QStringLiteral("Food");
            each.amount = exile ? 3 : 1;
            each.amountText = QString::number(each.amount);
        }
        if (each.amount >= 1 || each.kind == QLatin1String("LifeTotalHalfUp") ||
            (classifyCostPart(each).kind == CostPartKind::Sacrifice && isSourceSelector(each.selector)) ||
            (classifyCostPart(each).kind == CostPartKind::Discard && each.selector == QLatin1String("Hand"))) {
            if (each.kind == QLatin1String("PutCardToLibFromSameGrave")) {
                // t8-317: the payer picks the one graveyard both cards come from.
                links.append(ScriptAbility::parse(
                    QStringLiteral("DB$ ChoosePlayer | Defined$ %1 | Choices$ Player | ChoiceTitle$ Choose a graveyard")
                        .arg(who)));
            }
            if (classifyCostPart(each).kind == CostPartKind::GainLife) {
                // t8-317: the payer picks which opponent gains the life.
                links.append(ScriptAbility::parse(
                    QStringLiteral(
                        "DB$ ChoosePlayer | Defined$ %1 | Choices$ Opponent | ChoiceTitle$ Choose an opponent")
                        .arg(who)));
            }
            const QString where = each.description.section(QLatin1Char('/'), 0, 0);
            const bool takesControl = each.kind == QLatin1String("GainControl");
            const bool counterOnOther = takesControl || (classifyCostPart(each).kind == CostPartKind::AddCounter &&
                                                         !where.isEmpty() && where != QLatin1String("CARDNAME"));
            // t8-644: a per-counter cost on another permanent is one pick and PutCounter for each counter.
            // t8-319: control of several permanents is one ChooseCard of that many distinct ones (a pick per counter
            // would each be planned against the board before any of them changed hands, so one could repeat).
            const int rounds = counterOnOther && !takesControl && !perCounter.isEmpty() ? qMax(0, repeatPayments) : 1;
            const int takenCount = takesControl && !perCounter.isEmpty() ? qMax(0, repeatPayments) : 1;
            for (int round = 0; round < rounds; ++round) {
                if (takesControl && takenCount < 1) {
                    break;
                }
                links.append(linkOf(each, who));
                if (takesControl && takenCount > 1) {
                    links.last().params.append({QStringLiteral("Amount"), QString::number(takenCount)});
                }
                if (counterOnOther && round > 0) {
                    // A repeated pick (one per counter) leaves only its own card remembered for its PutCounter.
                    links.last().params.append({QStringLiteral("ForgetOtherRemembered"), QStringLiteral("True")});
                }
                if (takesControl) {
                    // t8-319: the permanent ChooseCard remembered changes hands to the payer.
                    QString take = QStringLiteral("DB$ GainControl | Defined$ Remembered");
                    if (who != QLatin1String("You")) {
                        take += QStringLiteral(" | NewController$ %1").arg(who);
                    }
                    links.append(ScriptAbility::parse(take));
                } else if (counterOnOther) {
                    // The permanent ChooseCard remembered gets the counters.
                    links.append(ScriptAbility::parse(
                        QStringLiteral("DB$ PutCounter | Defined$ Remembered | CounterType$ %1 | CounterNum$ %2")
                            .arg(each.selector, QString::number(each.amount))));
                }
            }
            if (each.kind == QLatin1String("RemoveAnyCounter") && !where.isEmpty() && !isSourceSelector(where)) {
                // t8-317: the permanent ChooseCard remembered loses one counter of any type.
                links.append(ScriptAbility::parse(
                    QStringLiteral("DB$ RemoveCounter | Defined$ Remembered | CounterType$ Any | CounterNum$ 1")));
            }
        }
    }
    return links;
}

namespace
{
QString textOf(const CostPart &part)
{
    const QString what = part.description.isEmpty() ? part.selector : part.description;
    // t5b-cost-unless: an SVar amount (`PayLife<X>`) is shown by its name; its number is worked out when planned.
    // A literal amount keeps its number, which the payer's plan may have changed (per-counter costs).
    bool numeric = false;
    part.amountText.toInt(&numeric);
    const QString number = numeric || part.amount >= 1 ? QString::number(part.amount) : part.amountText;
    if (classifyCostPart(part).kind == CostPartKind::PayLife) {
        return QStringLiteral("%1 life").arg(number);
    }
    if (part.kind == QLatin1String("LifeTotalHalfUp")) {
        return QStringLiteral("pay half your life, rounded up");
    }
    if (classifyCostPart(part).kind == CostPartKind::GainLife) {
        return QStringLiteral("%1 gains %2 life")
            .arg(part.selector == QLatin1String("Player.Opponent") || part.selector == QLatin1String("Opponent")
                     ? QStringLiteral("an opponent")
                     : part.selector,
                 number);
    }
    if (part.kind == QLatin1String("DamageYou")) {
        return QStringLiteral("take %1 damage").arg(number);
    }
    if (classifyCostPart(part).kind == CostPartKind::PayEnergy) {
        return QStringLiteral("pay %1 energy").arg(number);
    }
    if (part.kind == QLatin1String("Blight")) {
        return QStringLiteral("blight %1").arg(number);
    }
    if (part.kind == QLatin1String("Forage")) {
        return QStringLiteral("forage (sacrifice a Food or exile three cards from your graveyard)");
    }
    if (part.kind == QLatin1String("ExileAnyGrave")) {
        return QStringLiteral("exile it from the graveyard");
    }
    if (part.kind == QLatin1String("CollectEvidence")) {
        return QStringLiteral("collect evidence %1").arg(number);
    }
    if (part.kind == QLatin1String("ExiledMoveToGrave")) {
        if (part.selector == QLatin1String("Card.ExiledWithSource")) {
            return QStringLiteral("put %1 card(s) exiled with this into their owner's graveyard").arg(number);
        }
        return QStringLiteral("put %1 card(s) an opponent owns from exile into their graveyard").arg(number);
    }
    if (part.kind == QLatin1String("Draw")) {
        return QStringLiteral("draw %1 card(s)").arg(number);
    }
    if (classifyCostPart(part).kind == CostPartKind::Mill) {
        return QStringLiteral("mill %1 card(s)").arg(number);
    }
    if (classifyCostPart(part).kind == CostPartKind::Reveal) {
        return QStringLiteral("reveal %1 %2").arg(number).arg(what);
    }
    if (classifyCostPart(part).kind == CostPartKind::TapType) {
        return QStringLiteral("tap %1 %2").arg(number).arg(what);
    }
    if (classifyCostPart(part).kind == CostPartKind::Sacrifice && isSourceSelector(part.selector)) {
        return QStringLiteral("sacrifice this permanent");
    }
    if (classifyCostPart(part).kind == CostPartKind::Sacrifice) {
        return QStringLiteral("sacrifice %1 %2").arg(number).arg(what);
    }
    if (classifyCostPart(part).kind == CostPartKind::SubCounter) {
        return QStringLiteral("remove %1 %2 counter(s) from this permanent").arg(number).arg(part.selector);
    }
    if (part.kind == QLatin1String("RemoveAnyCounter")) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || isSourceSelector(where)) {
            return QStringLiteral("remove %1 counter(s) from this permanent").arg(number);
        }
        return QStringLiteral("remove %1 counter(s) from a permanent you control").arg(number);
    }
    if (part.kind == QLatin1String("PutCardToLibFromSameGrave")) {
        return QStringLiteral("put %1 card(s) from one graveyard into their owner's library").arg(number);
    }
    if (classifyCostPart(part).kind == CostPartKind::AddCounter) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || where == QLatin1String("CARDNAME")) {
            return QStringLiteral("put %1 %2 counter(s) on this permanent").arg(number).arg(part.selector);
        }
        const QString words = part.description.section(QLatin1Char('/'), 1);
        return QStringLiteral("put %1 %2 counter(s) on %3")
            .arg(number)
            .arg(part.selector)
            .arg(words.isEmpty() ? where : words);
    }
    if (part.kind == QLatin1String("ExileFromStack")) {
        return QStringLiteral("exile this spell");
    }
    if (part.kind == QLatin1String("ExileFromTop")) {
        return QStringLiteral("exile the top %1 card(s) of your library").arg(number);
    }
    if (part.kind == QLatin1String("FlipCoin")) {
        return number == QLatin1String("1") ? QStringLiteral("flip a coin")
                                            : QStringLiteral("flip %1 coins").arg(number);
    }
    if (part.kind == QLatin1String("GainControl")) {
        return QStringLiteral("gain control of %1").arg(what);
    }
    if (part.kind == QLatin1String("AddMana")) {
        return QStringLiteral("add {%1}").arg(part.selector);
    }
    if (classifyCostPart(part).kind == CostPartKind::Behold) {
        return QStringLiteral("behold %1").arg(what);
    }
    if (const std::optional<DefinedCostSource> priced = definedCostSource(part.kind)) {
        return priced->reduce > 0 ? QStringLiteral("its mana cost reduced by {%1}").arg(priced->reduce)
                                  : QStringLiteral("its mana cost");
    }
    if (classifyCostPart(part).kind == CostPartKind::ReturnToHand) {
        return QStringLiteral("return %1 %2 you control to your hand").arg(number).arg(what);
    }
    if (classifyCostPart(part).kind == CostPartKind::ExileFromGrave) {
        return QStringLiteral("exile %1 %2 from your graveyard").arg(number).arg(what);
    }
    if (classifyCostPart(part).kind == CostPartKind::Exile) {
        return QStringLiteral("exile %1 %2 you control").arg(number).arg(what);
    }
    if (part.selector == QLatin1String("Hand")) {
        return QStringLiteral("discard your hand");
    }
    return QStringLiteral("discard %1 %2")
        .arg(number)
        .arg(part.selector == QLatin1String("Random") ? QStringLiteral("card(s) at random") : what);
}
} // namespace

QString UnlessSpec::partText() const
{
    QStringList texts;
    for (const CostPart &each : allParts()) {
        if (each.amount >= 1 || UnlessSpec::isVariableAmount(each) || each.kind == QLatin1String("LifeTotalHalfUp") ||
            definedCostSource(each.kind) || each.kind == QLatin1String("Forage") ||
            (classifyCostPart(each).kind == CostPartKind::Sacrifice && isSourceSelector(each.selector)) ||
            (classifyCostPart(each).kind == CostPartKind::Discard && each.selector == QLatin1String("Hand"))) {
            texts.append(textOf(each));
        }
    }
    return texts.join(QStringLiteral(", "));
}

ScriptAbility UnlessSpec::stripped(const ScriptAbility &link)
{
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (!isUnlessKey(pair.first)) {
            result.params.append(pair);
        }
    }
    return result;
}

ScriptAbility UnlessSpec::fromTriggerCost(const ScriptAbility &link)
{
    if (!link.isValid() || link.kind != QLatin1String("AB") || !link.has(QStringLiteral("Cost"))) {
        return link;
    }
    QString cost = link.param(QStringLiteral("Cost")).trimmed();
    // t8-764: "put a card exiled with it into its owner's graveyard. If you do, ...": a lone such cost is not a
    // choice; it is paid without a question whenever the source has a card to give (Foreboding Steamboat).
    static const QRegularExpression exiledWithOnly(
        QStringLiteral("^ExiledMoveToGrave<[^/<>]*/Card\\.ExiledWithSource(/[^<>]*)?>$"));
    if (exiledWithOnly.match(cost).hasMatch()) {
        cost = QStringLiteral("Mandatory ") + cost;
    }
    ScriptAbility result = link;
    result.params.clear();
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("Cost")) {
            result.params.append(pair);
        }
    }
    if (cost.isEmpty() || cost == QLatin1String("0")) {
        return result; // nothing to pay
    }
    // A link that already has an UnlessCost$ can't carry two: the doubled text parses as no supported cost, so the
    // link is refused with `trigger-cost:` rather than run free.
    const bool taken = link.has(QStringLiteral("UnlessCost"));
    result.params.append({QStringLiteral("UnlessTriggerCost"), cost});
    if (taken) {
        return result;
    }
    result.params.append({QStringLiteral("UnlessCost"), cost});
    result.params.append({QStringLiteral("UnlessPayer"), QStringLiteral("You")});
    result.params.append({QStringLiteral("UnlessSwitched"), QStringLiteral("True")});
    return result;
}

} // namespace rules
