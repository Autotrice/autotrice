// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "target_spec.h"

#include "count_expr.h"
#include "player_spec.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>

namespace rules
{

namespace
{

/// T6-PLAYER-BASE: a player term handed to the target reader is read by the shared player reader (PlayerSpec), and
/// only the restrictions TargetSpec can enforce when the target is picked are kept: the base (any player / the
/// caster's opponents), whose turn it is (`Player.ActivePlayer`, `Opponent.ActivePlayer`), more lands than you,
/// and the exclusions `Player.!CardOwner` / `Player.!EnchantedBy`. A form with another property
/// (`Player.OpponentOf TriggeredPlayer+...`) is left to the caller, which names the parameter that sent it.
bool readPlayerTerm(const QString &part, TargetSpec &spec, bool &anyTurnPlayerTerm, bool &anyPlainPlayerTerm)
{
    using K = PlayerSpec::Kind;
    // `Player.!TriggeredActivator` / `Opponent.!TriggeredActivator`: every player (or every opponent of the caster),
    // except the one who activated the trigger. The link must run in a trigger whose event names the activator
    // (script_support), and the server drops that player when the target is picked.
    if (part.startsWith(QLatin1String("Player.!")) || part.startsWith(QLatin1String("Opponent.!"))) {
        const bool opponents = part.startsWith(QLatin1String("Opponent"));
        const PlayerSpec inner = PlayerSpec::parse(part.mid(part.indexOf(QLatin1Char('!')) + 1));
        if (inner.kind == K::TriggeredActivator) {
            spec.notTriggeredActivator = true;
            anyTurnPlayerTerm = anyPlainPlayerTerm = true;
            if (opponents) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        }
        // Another `!` property (`Player.!CardOwner`, `Player.!EnchantedBy`) is read by the shared reader below.
    }
    const PlayerSpec who = PlayerSpec::parse(part);
    switch (who.kind) {
        case K::Each:
            spec.players = TargetSpec::Any;
            anyTurnPlayerTerm = anyPlainPlayerTerm = true;
            return true;
        case K::Opponents:
            anyTurnPlayerTerm = anyPlainPlayerTerm = true;
            if (spec.players == TargetSpec::None) {
                spec.players = TargetSpec::OpponentsOnly;
            }
            return true;
        case K::ActivePlayer:
            spec.activeOnly = true;
            anyPlainPlayerTerm = true;
            if (who.base == K::Opponents) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        case K::MoreLandsThanYou:
            spec.moreLandsThanYou = true;
            anyTurnPlayerTerm = true;
            if (who.opponentsOnly) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        // Lost life this turn: the turn history answers it for the target picker (playerTargetLegality). Only the
        // `Player.` base is read: an `Opponent.` spelling would otherwise widen to every player.
        case K::LostLifeThisTurn:
            if (part != QLatin1String("Player.LostLifeThisTurn")) {
                return false;
            }
            spec.lostLifeThisTurn = true;
            anyTurnPlayerTerm = true;
            spec.players = TargetSpec::Any;
            return true;
        case K::MoreLifeThanYou:
            // `Player.hasMoreLife` / `Player.hasMoreLifeThanYou`: the player's life beats the caster's, read by the
            // picker as of activation (Keeper of the Flame).
            spec.moreLifeThanYou = true;
            anyTurnPlayerTerm = true;
            if (who.opponentsOnly) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        case K::CardOwner:
            // `Player.!CardOwner` (Crown of Doom): another player than the source card's owner. The positive form
            // is a resolution reference, not a target restriction, so it stays unsupported here.
            if (!who.negated) {
                return false;
            }
            spec.notCardOwner = true;
            anyTurnPlayerTerm = anyPlainPlayerTerm = true;
            if (who.base == K::Opponents) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        case K::EnchantedPlayer:
            // `Player.!EnchantedBy` (Curse of Surveillance): another player than the one the source Aura enchants.
            if (!who.negated) {
                return false;
            }
            spec.notEnchantedBy = true;
            anyTurnPlayerTerm = anyPlainPlayerTerm = true;
            if (who.base == K::Opponents) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
            return true;
        default:
            return false;
    }
}

} // namespace

namespace
{

/// The shared body of TargetSpec::parse / parseWithSVars: @p svars, when given, is the face's SVar map the selector's
/// X, Y or named-value stat test is read against (ValidSelector::parseWithSVars).
TargetSpec parseTargets(const QString &text,
                        bool allowX,
                        bool allowCombatRefs,
                        bool allowY,
                        bool allowNamedVar,
                        const QMap<QString, QString> *svars,
                        bool allowAttackingRefs = false)
{
    TargetSpec spec;
    QStringList cardParts;
    bool anyTurnPlayerTerm = false;  // a player term with no whose-turn restriction
    bool anyPlainPlayerTerm = false; // a player term without withMoreLandsThanYou
    for (const QString &alternative : text.trimmed().split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        if (part == QLatin1String("Player")) {
            spec.players = TargetSpec::Any;
            anyTurnPlayerTerm = true;
            anyPlainPlayerTerm = true;
        } else if (part == QLatin1String("Opponent") || part == QLatin1String("Player.Opponent") ||
                   part == QLatin1String("Player.Other")) {
            anyTurnPlayerTerm = true;
            anyPlainPlayerTerm = true;
            if (spec.players == TargetSpec::None) {
                spec.players = TargetSpec::OpponentsOnly;
            }
        } else if (part == QLatin1String("Player.Opponent+Active")) {
            spec.activeOnly = true;
            anyPlainPlayerTerm = true;
            if (spec.players == TargetSpec::None) {
                spec.players = TargetSpec::OpponentsOnly;
            }
        } else if (part == QLatin1String("Any")) {
            anyTurnPlayerTerm = true;
            anyPlainPlayerTerm = true;
            spec.players = TargetSpec::Any;
            spec.cardTerms.append(part);
            cardParts << QStringLiteral("Creature") << QStringLiteral("Planeswalker") << QStringLiteral("Battle");
        } else if (part.startsWith(QLatin1String("Any."))) {
            // J5e: `Any.!Dinosaur`: players plus a creature, planeswalker or battle that has the properties. A property
            // only a card can answer (`wasDealtDamageThisTurn`) would silently drop the players, so it is refused.
            const QStringList props = part.mid(4).split(QLatin1Char('+'));
            bool playersToo = true;
            for (const QString &prop : props) {
                if (prop == QLatin1String("wasDealtDamageThisTurn")) {
                    // A player can answer it too: the damage dealt to them this turn (playerTargetLegality reads
                    // the turn history). The card side reads marked damage, as it always has.
                    spec.wasDealtDamageThisTurn = true;
                } else if (!ValidSelector::isPlayerNeutralProp(prop)) {
                    playersToo = false;
                }
            }
            if (!playersToo) {
                spec.unsupported.append(QStringLiteral("ValidTgts.") + part);
                continue;
            }
            anyTurnPlayerTerm = true;
            spec.players = TargetSpec::Any;
            spec.cardTerms.append(part);
            for (const char *type : {"Creature", "Planeswalker", "Battle"}) {
                cardParts << QString::fromLatin1(type) + QLatin1Char('.') + part.mid(4);
            }
        } else if (part == QLatin1String("Player.wasDealtDamageThisTurnBySource") ||
                   part == QLatin1String("Player.wasDealtCombatDamageThisTurnBySource")) {
            spec.dealtDamageBySource = true;
            spec.dealtDamageBySourceCombat = part.contains(QLatin1String("Combat"));
            anyTurnPlayerTerm = true;
            spec.players = TargetSpec::Any;
        } else if (part == QLatin1String("Player.attackedWithCreaturesThisTurn") ||
                   part == QLatin1String("Opponent.attackedWithCreaturesThisTurn")) {
            // The targeted player must have attacked with a creature this turn. Like withMoreLandsThanYou, a plain
            // player term in the same list lifts the restriction.
            spec.attackedWithCreaturesThisTurn = true;
            anyTurnPlayerTerm = true;
            if (part.startsWith(QLatin1String("Opponent"))) {
                if (spec.players == TargetSpec::None) {
                    spec.players = TargetSpec::OpponentsOnly;
                }
            } else {
                spec.players = TargetSpec::Any;
            }
        } else if (part.startsWith(QLatin1String("Player")) || part.startsWith(QLatin1String("Opponent"))) {
            if (!readPlayerTerm(part, spec, anyTurnPlayerTerm, anyPlainPlayerTerm)) {
                spec.unsupported.append(QStringLiteral("ValidTgts.") + part);
            }
        } else {
            spec.cardTerms.append(part);
            cardParts.append(part);
        }
    }
    // The broader term wins: `Player,Player.Opponent+Active` allows any player on any turn, and
    // `Player,Opponent.withMoreLandsThanYou` allows any player, lands or not.
    spec.activeOnly = spec.activeOnly && !anyTurnPlayerTerm;
    spec.moreLandsThanYou = spec.moreLandsThanYou && !anyPlainPlayerTerm;
    spec.moreLifeThanYou = spec.moreLifeThanYou && !anyPlainPlayerTerm;
    spec.attackedWithCreaturesThisTurn = spec.attackedWithCreaturesThisTurn && !anyPlainPlayerTerm;
    spec.lostLifeThisTurn = spec.lostLifeThisTurn && !anyPlainPlayerTerm;
    spec.wasDealtDamageThisTurn = spec.wasDealtDamageThisTurn && !anyPlainPlayerTerm;
    spec.dealtDamageBySource = spec.dealtDamageBySource && !anyPlainPlayerTerm;
    spec.dealtDamageBySourceCombat = spec.dealtDamageBySourceCombat && spec.dealtDamageBySource;
    if (!cardParts.isEmpty()) {
        spec.hasCards = true;
        // T5A-SEL-SPELL-BASE: a `ValidTgts$` names what a link may target, and a link's target may be a spell or
        // an ability on the stack (a counterspell, a copy effect, a ChangeZone from the stack): read the stack
        // bases here, where the API's own target list says the stack is what it targets.
        const QString cardText = cardParts.join(QLatin1Char(','));
        spec.cards = svars ? ValidSelector::parseWithSVars(cardText, svars, allowCombatRefs, allowAttackingRefs)
                           : ValidSelector::parse(cardText, {.allowX = allowX,
                                                             .allowY = allowY,
                                                             .allowCombatRefs = allowCombatRefs,
                                                             .allowNamedVar = allowNamedVar,
                                                             .allowStackAbilityBase = true,
                                                             .allowAttackingRefs = allowAttackingRefs});
        // T6-SEL-SPELL-BASE: name the parameter that sent the selector, like the player forms above, so a bare tag
        // (`Unreadable`, `hasManaAbility`) groups with every other `ValidTgts$` row instead of hiding in `(bare)`.
        for (const QString &reason : spec.cards.unsupported) {
            spec.unsupported.append(
                reason.startsWith(QLatin1String("ValidTgts.")) ? reason : QStringLiteral("ValidTgts.") + reason);
        }
    }
    return spec;
}

} // namespace

TargetSpec TargetSpec::parse(const QString &text, bool allowX, bool allowCombatRefs, bool allowY, bool allowNamedVar)
{
    return parseTargets(text, allowX, allowCombatRefs, allowY, allowNamedVar, nullptr);
}

TargetSpec TargetSpec::parseWithSVars(const QString &text,
                                      const QMap<QString, QString> *svars,
                                      bool allowCombatRefs,
                                      bool allowAttackingRefs)
{
    return parseTargets(text, true, allowCombatRefs, true, true, svars, allowAttackingRefs);
}

namespace
{
/// Whether a count a `ValidAfterStack$` form compares with can be worked out: a number, or an SVar expression the
/// face's @p svars define and the count reader understands.
bool afterStackAmountReadable(const QString &amount, const QMap<QString, QString> *svars)
{
    bool ok = false;
    amount.toInt(&ok);
    if (ok) {
        return true;
    }
    return svars && CountExpr::parseAmount(amount, *svars).isSupported();
}
} // namespace

AfterStackTargets AfterStackTargets::parse(const QString &value, const QMap<QString, QString> *svars)
{
    AfterStackTargets out;
    const QString text = value.trimmed();
    if (text.isEmpty()) {
        return out;
    }
    out.written = true;
    const QString prefix = QStringLiteral("Ability.IsTargeting ");
    if (!text.startsWith(prefix)) {
        out.unsupported.append(text); // `Spell.<props>` is the MayPlay static form, another mechanism
        return out;
    }
    const QString selector = text.mid(prefix.size()).trimmed();
    const int dot = selector.indexOf(QLatin1Char('.'));
    const QString base = dot > 0 ? selector.left(dot) : QString();
    const QString prop = dot > 0 ? selector.mid(dot + 1) : selector;
    // The counted forms: `HasCardsInHand_<card selector>_<GE|LE|EQ><amount>` and the graveyard spelling. The amount
    // may be an SVar (`Y`), which the picker works out from the board.
    static const QString handWord = QStringLiteral("HasCardsInHand_");
    static const QString yardWord = QStringLiteral("HasCardsInGraveyard_");
    const bool inHand = prop.startsWith(handWord);
    const bool inYard = prop.startsWith(yardWord);
    if (inHand || inYard) {
        out.counted = inHand ? Counted::Hand : Counted::Graveyard;
        const QString rest = prop.mid(inHand ? handWord.size() : yardWord.size());
        const int underscore = rest.lastIndexOf(QLatin1Char('_'));
        const QString suffix = underscore > 0 ? rest.mid(underscore + 1) : QString();
        for (const auto &[word, cmp] : {std::pair{QStringLiteral("GE"), PlayerSpec::CountCompare::AtLeast},
                                        std::pair{QStringLiteral("LE"), PlayerSpec::CountCompare::AtMost},
                                        std::pair{QStringLiteral("EQ"), PlayerSpec::CountCompare::Exactly}}) {
            if (suffix.startsWith(word) && suffix.size() > word.size()) {
                out.compare = cmp;
                out.amount = suffix.mid(word.size());
            }
        }
        if (out.compare == PlayerSpec::CountCompare::None) {
            out.unsupported.append(text);
            return out;
        }
        out.selector = ValidSelector::parse(rest.left(underscore));
        if (!out.selector.isSupported() || !afterStackAmountReadable(out.amount, svars)) {
            out.unsupported.append(text);
            return out;
        }
        if (base == QLatin1String("Opponent") || base == QLatin1String("Player.Opponent") ||
            base == QLatin1String("Player.Other")) {
            out.spec.players = TargetSpec::OpponentsOnly;
        } else if (base == QLatin1String("Player")) {
            out.spec.players = TargetSpec::Any;
        } else {
            out.unsupported.append(text);
        }
        return out;
    }
    out.spec = TargetSpec::parseWithSVars(selector, svars);
    // The ability's target is a player: a card alternative, or a selector with no player term, has nothing this
    // restriction can be tested against.
    if (!out.spec.isSupported() || out.spec.players == TargetSpec::None || out.spec.hasCards) {
        out.unsupported.append(text);
    }
    return out;
}

ControllerProperty parseControllerProperty(const QString &text)
{
    // The one property whose meaning the target picker can judge: Forge's `cmcLECardsInGraveyard`.
    if (text.trimmed() == QLatin1String("cmcLECardsInGraveyard")) {
        return ControllerProperty::ManaValueAtMostGraveyard;
    }
    return ControllerProperty::None;
}

bool controllerPropertyMatches(ControllerProperty property, int manaValue, int graveyardSize)
{
    switch (property) {
        case ControllerProperty::ManaValueAtMostGraveyard:
            return manaValue >= 0 && graveyardSize >= 0 && manaValue <= graveyardSize;
        case ControllerProperty::None:
            break;
    }
    return false;
}

StackTargetKinds StackTargetKinds::parse(const QString &text, const Options &options)
{
    StackTargetKinds kinds;
    for (const QString &raw : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        if (part.isEmpty()) {
            continue;
        }
        Term term;
        QStringList cardWords;
        bool ok = true;
        // `Spell.singleTarget+IsTargeting You`: the dotted words before the first `+` shape the stack object, the
        // `+` filters constrain what it targets.
        const QStringList filters = part.split(QLatin1Char('+'));
        for (int i = 1; i < filters.size() && ok; ++i) {
            const QString filter = filters.at(i).trimmed();
            if (options.isTargeting && filter == QLatin1String("IsTargeting Self")) {
                term.targeting = Targeting::Self;
            } else if (options.isTargeting && filter == QLatin1String("IsTargeting You")) {
                term.targeting = Targeting::You;
            } else {
                ok = false;
            }
        }
        const QStringList pieces = filters.first().trimmed().split(QLatin1Char('.'));
        const QString word = pieces.first().trimmed();
        if (word == QLatin1String("Spell")) {
            term.kind = Kind::Spell;
        } else if (word == QLatin1String("Activated")) {
            term.kind = Kind::Activated;
        } else if (word == QLatin1String("Triggered")) {
            term.kind = Kind::Triggered;
        } else if (options.spellAbilityBase && word == QLatin1String("SpellAbility")) {
            term.kind = Kind::Any;
        } else if (ValidSelector::parse(word).isSupported()) {
            // T6-SEL-SPELL-BASE: a card word names a spell of that kind, the way Forge writes it:
            // `TargetType$ Instant,Sorcery,Triggered` takes an instant or sorcery spell (or a triggered ability).
            term.kind = Kind::Spell;
            cardWords.append(word);
        } else {
            kinds.unsupported.append(part);
            continue;
        }
        for (int i = 1; i < pieces.size() && ok; ++i) {
            const QString limit = pieces.at(i).trimmed();
            if (limit == QLatin1String("YouCtrl")) {
                ok = ok && term.ctrl == Ctrl::Any;
                term.ctrl = Ctrl::You;
            } else if (limit == QLatin1String("YouDontCtrl") || limit == QLatin1String("OppCtrl")) {
                ok = ok && term.ctrl == Ctrl::Any;
                term.ctrl = Ctrl::NotYou;
            } else if (options.singleTarget &&
                       (limit == QLatin1String("singleTarget") || limit == QLatin1String("numTargets EQ1"))) {
                term.singleTarget = true;
            } else if (options.minTargets && limit == QLatin1String("numTargets GE1")) {
                term.minTargets = 1;
            } else if (term.kind == Kind::Spell && !limit.isEmpty()) {
                cardWords.append(limit);
            } else {
                ok = false;
            }
        }
        if (!cardWords.isEmpty()) {
            term.hasSelector = true;
            term.selector = ValidSelector::parse(QStringLiteral("Card.") + cardWords.join(QLatin1Char('+')));
            ok = ok && term.selector.isSupported();
        }
        if (!ok) {
            kinds.unsupported.append(part);
            continue;
        }
        kinds.spell = kinds.spell || term.kind == Kind::Spell || term.kind == Kind::Any;
        kinds.activated = kinds.activated || term.kind == Kind::Activated || term.kind == Kind::Any;
        kinds.triggered = kinds.triggered || term.kind == Kind::Triggered || term.kind == Kind::Any;
        kinds.terms.append(term);
    }
    return kinds;
}

bool StackTargetKinds::allowsKind(const QString &kind, bool youControl) const
{
    // Only the base and whose it is: the caller asks before its targets exist.
    for (const Term &term : terms) {
        const bool kindOk = term.kind == Kind::Any || (term.kind == Kind::Spell && kind == QLatin1String("Spell")) ||
                            (term.kind == Kind::Activated && kind == QLatin1String("Activated")) ||
                            (term.kind == Kind::Triggered && kind == QLatin1String("Triggered"));
        if (kindOk && !((term.ctrl == Ctrl::You && !youControl) || (term.ctrl == Ctrl::NotYou && youControl))) {
            return true;
        }
    }
    return terms.isEmpty() && kind == QLatin1String("Spell");
}

bool targetTypeMatches(const StackTargetKinds &spec, const StackTargetFacts &facts)
{
    if (spec.terms.isEmpty()) {
        return facts.kind == QLatin1String("Spell");
    }
    for (const StackTargetKinds::Term &term : spec.terms) {
        const bool kindOk =
            term.kind == StackTargetKinds::Kind::Any ||
            (term.kind == StackTargetKinds::Kind::Spell && facts.kind == QLatin1String("Spell")) ||
            (term.kind == StackTargetKinds::Kind::Activated && facts.kind == QLatin1String("Activated")) ||
            (term.kind == StackTargetKinds::Kind::Triggered && facts.kind == QLatin1String("Triggered"));
        if (!kindOk) {
            continue;
        }
        if ((term.ctrl == StackTargetKinds::Ctrl::You && !facts.youControl) ||
            (term.ctrl == StackTargetKinds::Ctrl::NotYou && facts.youControl)) {
            continue;
        }
        if (term.hasSelector && term.selector.matches(facts.card) != Match::Yes) {
            continue;
        }
        if (term.singleTarget && facts.targetCount != 1) {
            continue;
        }
        if (facts.targetCount < term.minTargets) {
            continue;
        }
        const bool targetsOk = (term.targeting != StackTargetKinds::Targeting::Self || facts.targetsSelf) &&
                               (term.targeting != StackTargetKinds::Targeting::You || facts.targetsYou);
        if (targetsOk) {
            return true;
        }
    }
    return false;
}

QStringList targetCountReasons(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    QStringList reasons;
    const TargetCountBounds bounds = targetCountBounds(ability);
    const bool minIsNumber = !bounds.amounts.contains(QStringLiteral("TargetMin"));
    const bool maxIsNumber = !bounds.amounts.contains(QStringLiteral("TargetMax"));
    for (const QString &key : bounds.amounts) {
        const CountExpr expr = CountExpr::parseAmount(ability.param(key).trimmed(), svars);
        if (!ability.has(QStringLiteral("ValidTgts")) || !expr.isSupported() || expr.usesTarget() ||
            expr.usesParentTarget()) {
            reasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, key));
        }
    }
    if ((minIsNumber && bounds.min < 0) || (maxIsNumber && bounds.max < 1) ||
        (minIsNumber && maxIsNumber && ability.has(QStringLiteral("TargetMin")) && bounds.min > bounds.max)) {
        reasons.append(QStringLiteral("targets:many"));
    }
    // "X target lands" with a cost of X: nothing ties the X that was paid to the number of targets.
    static const QRegularExpression xInCost(QStringLiteral("(^|[ <])X([ >/]|$)"));
    if (svars.value(QStringLiteral("X")).trimmed().startsWith(QLatin1String("TargetedObjects$")) &&
        xInCost.match(ability.param(QStringLiteral("Cost"))).hasMatch()) {
        reasons.append(QStringLiteral("expr:%1.Cost").arg(ability.api));
    }
    return reasons;
}

TargetCountBounds targetCountBounds(const ScriptAbility &ability)
{
    TargetCountBounds bounds;
    // Forge's default minimum: none when the link may take several targets, one otherwise. A divided link takes
    // several even without TargetMax$ (DividedAsYouChoose$ N splits N among them).
    bounds.min = mayTakeSeveralTargets(ability) || ability.has(QStringLiteral("DividedAsYouChoose")) ? 0 : 1;
    const auto read = [&](const QString &key, int *number) {
        if (!ability.has(key)) {
            return;
        }
        bool isNumber = false;
        const int value = ability.param(key).trimmed().toInt(&isNumber);
        if (isNumber) {
            *number = value;
        } else {
            bounds.amounts.append(key);
        }
    };
    read(QStringLiteral("TargetMax"), &bounds.max);
    read(QStringLiteral("TargetMin"), &bounds.min);
    return bounds;
}

TargetZones TargetZones::parse(const ScriptAbility &ability)
{
    TargetZones out;
    if (!ability.has(QStringLiteral("TgtZone")) || !ability.has(QStringLiteral("ValidTgts"))) {
        return out;
    }
    out.written = true;
    static const QStringList known = {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"),
                                      QStringLiteral("Exile"), QStringLiteral("Stack")};
    for (const QString &raw : ability.param(QStringLiteral("TgtZone")).split(QLatin1Char(','))) {
        const QString zone = raw.trimmed();
        if (known.contains(zone)) {
            if (!out.zones.contains(zone)) {
                out.zones.append(zone);
            }
        } else {
            out.unsupported.append(zone);
        }
    }
    return out;
}

QStringList targetZoneRoute(const QString &api)
{
    // PER-API routing list: the zones a link of @p api may pick its target in, from what the resolve side reads.
    // Server targets are battlefield-only unless the effect family widens them (EffectHandler::targetZonesFor), so an
    // API is listed here only when its family (or the shared picker) reads TgtZone$ for those zones.
    static const QHash<QString, QStringList> routes = {
        // The counter families put counters on a card in these zones (never on a stack object).
        {QStringLiteral("PutCounter"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile")}},
        {QStringLiteral("RemoveCounter"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile")}},
        {QStringLiteral("AddOrRemoveCounter"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile")}},
        // A counterspell's target is a spell on the stack, judged beside its TargetType$.
        {QStringLiteral("Counter"), {QStringLiteral("Stack")}},
        // TargetOnly only chooses, so the target may be in any zone the reader knows.
        {QStringLiteral("TargetOnly"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile"),
          QStringLiteral("Stack")}},
        // An Effect remembers its target and applies its statics to it (EffectStaticHandler reads the target).
        {QStringLiteral("Effect"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Stack")}},
        // An Animate changes a spell on the stack too ("target spell or permanent becomes red"), and its buff is
        // keyed by card, so the stack is offered beside the battlefield.
        {QStringLiteral("Animate"), {QStringLiteral("Battlefield"), QStringLiteral("Stack")}},
        // A Pump grants a keyword to a card in a graveyard (flashback, encore, ...); PumpZone$ applies it there.
        {QStringLiteral("Pump"), {QStringLiteral("Battlefield"), QStringLiteral("Graveyard")}},
        {QStringLiteral("PumpAll"), {QStringLiteral("Battlefield"), QStringLiteral("Graveyard")}},
        // Branch hands its target to a TargetOnly carrier link, which reads TgtZone$ itself.
        {QStringLiteral("Branch"),
         {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Stack")}},
        // The flip/choice/repeat links only pick the target their branches read.
        {QStringLiteral("FlipCoin"), {QStringLiteral("Battlefield"), QStringLiteral("Stack")}},
        {QStringLiteral("GenericChoice"), {QStringLiteral("Battlefield"), QStringLiteral("Stack")}},
        {QStringLiteral("RepeatEach"), {QStringLiteral("Battlefield"), QStringLiteral("Stack")}},
        // A vote names the spell it votes on, which is on the stack (Split Decision).
        {QStringLiteral("Vote"), {QStringLiteral("Stack")}},
        // An Aura spell targets what its Enchant ability says (CR 303.4a); `Enchant:Creature.inZoneGraveyard`
        // (Animate Dead) picks a card in a graveyard (effecthandlers::auraSpellLink writes TgtZone$ then).
        {QStringLiteral("Attach"), {QStringLiteral("Battlefield"), QStringLiteral("Graveyard")}},
        // A graveyard choice names the cards it picks there (Command the Dreadhorde); the battlefield stays for
        // the ordinary "choose a permanent" form.
        {QStringLiteral("ChooseCard"), {QStringLiteral("Battlefield"), QStringLiteral("Graveyard")}},
    };
    return routes.value(api);
}

bool targetZonesSupported(const ScriptAbility &ability)
{
    const TargetZones read = TargetZones::parse(ability);
    if (!read.written) {
        return ability.has(QStringLiteral("TgtZone")) && !ability.has(QStringLiteral("ValidTgts")) &&
               (ability.api == QLatin1String("PutCounter") || ability.api == QLatin1String("RemoveCounter") ||
                ability.api == QLatin1String("AddOrRemoveCounter"));
    }
    if (!read.unsupported.isEmpty() || read.zones.isEmpty()) {
        return false;
    }
    const QStringList route = targetZoneRoute(ability.api);
    for (const QString &zone : read.zones) {
        if (!route.contains(zone)) {
            return false;
        }
    }
    if (ability.api == QLatin1String("Counter")) {
        return ability.has(QStringLiteral("TargetType"));
    }
    return true;
}

QStringList targetZoneNames(const ScriptAbility &ability)
{
    if (!targetZonesSupported(ability)) {
        return {};
    }
    return TargetZones::parse(ability).zones;
}

bool mayTakeSeveralTargets(const ScriptAbility &ability)
{
    const QString max = ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed();
    return max != QLatin1String("0") && max != QLatin1String("1");
}

QStringList playerOnlyTargetReasons(const ScriptAbility &ability)
{
    QStringList reasons;
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        return reasons;
    }
    const QString value = ability.param(QStringLiteral("ValidTgts"));
    const TargetSpec target = TargetSpec::parse(value);
    // One player: the handler acts for them (shuffles their library, asks them to scry). A card or a mixed list is
    // something else's pick. A selector the parser can't read is already reported by the caller's ValidTgts check.
    if (target.players == TargetSpec::None || target.hasCards) {
        reasons.append(QStringLiteral("valid:%1").arg(value));
    }
    const TargetCountBounds bounds = targetCountBounds(ability);
    if (!bounds.amounts.isEmpty() || bounds.min < 1 || bounds.max != 1) {
        reasons.append(QStringLiteral("targets:many"));
    }
    return reasons;
}

QStringList attributedZoneReasons(const QStringList &reasons)
{
    // The zone words a list parameter may name, plus `All` (a whole set of zones, written by AffectedZone$).
    static const QStringList zoneWords = {
        QStringLiteral("Battlefield"), QStringLiteral("Stack"),     QStringLiteral("Graveyard"),
        QStringLiteral("Library"),     QStringLiteral("Hand"),      QStringLiteral("Exile"),
        QStringLiteral("Command"),     QStringLiteral("Sideboard"), QStringLiteral("All")};
    QStringList out;
    for (const QString &reason : reasons) {
        if (!reason.contains(QLatin1Char(','))) {
            out.append(reason);
            continue;
        }
        const QStringList parts = reason.split(QLatin1Char(','), Qt::SkipEmptyParts);
        const QString head = parts.first().trimmed();
        // The first word ends with the zone that opened the list (`...Origin.Hand`); what remains is the tag prefix.
        QString zone;
        for (const QString &word : zoneWords) {
            if (head.endsWith(word) && word.size() > zone.size()) {
                zone = word;
            }
        }
        if (zone.isEmpty()) {
            out.append(reason); // not a zone list (a selector list, say): keep it whole
            continue;
        }
        const QString prefix = head.left(head.size() - zone.size());
        out.append(head);
        for (qsizetype i = 1; i < parts.size(); ++i) {
            const QString part = parts.at(i).trimmed();
            out.append(zoneWords.contains(part) ? prefix + part : part);
        }
    }
    return out;
}

} // namespace rules
