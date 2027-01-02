#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_offer_lifecycle.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/resolve_targets_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace resolveinternal;

namespace
{

/// The count comparison a `ValidTgts$` player term carries (`Player.OpponentOf TriggeredPlayer+
/// withMoreCreaturesThanTriggeredPlayer`), or a spec with CompareCount::None. The first comma term that carries one
/// wins: the alternatives are separate target lists, and the picker filters each candidate with it.
rules::PlayerSpec comparedPlayerOf(const QString &valid)
{
    for (const QString &part : rules::splitTrimmed(valid, QLatin1Char(','), Qt::KeepEmptyParts)) {
        const rules::PlayerSpec who = rules::PlayerSpec::parse(part);
        if (who.hasPlayerCompare()) {
            return who;
        }
    }
    return {};
}

/// The player a trigger's event is about (TriggeredPlayer), when @p targeting is that offered trigger.
const Server_Player *triggeredPlayerOf(const Server_Card *targeting)
{
    if (!targeting || !targeting->isOfferedTrigger() || !targeting->getZone() || !targeting->getZone()->getPlayer()) {
        return nullptr;
    }
    Server_Game *game = targeting->getZone()->getPlayer()->getGame();
    const int id = targeting->getOfferedEvent().player;
    if (!game || id < 0) {
        return nullptr;
    }
    return dynamic_cast<Server_Player *>(game->getPlayers().value(id, nullptr));
}

} // namespace

namespace resolveinternal
{

/// Whether @p player can be targeted by a spell with @p spec (written as @p valid). Fills @p reason when not.
Legality playerTargetLegality(const rules::TargetSpec &spec,
                              const QString &valid,
                              const Server_Player *caster,
                              const Server_Player *player,
                              QString &reason,
                              const rules::CardScriptLibrary *library,
                              const Server_Card *targeting)
{
    if (spec.players == rules::TargetSpec::None) {
        reason = QStringLiteral("this spell can't target a player (%1)").arg(valid);
        return Legality::Illegal;
    }
    if (player->getConceded()) {
        reason = QStringLiteral("the targeted player has left the game");
        return Legality::Illegal;
    }
    if (spec.players == rules::TargetSpec::OpponentsOnly && player == caster) {
        reason = QStringLiteral("this spell targets an opponent, not you");
        return Legality::Illegal;
    }
    if (spec.activeOnly && player->getPlayerId() != player->getGame()->turn().getActivePlayer()) {
        reason = QStringLiteral("this spell targets the opponent whose turn it is");
        return Legality::Illegal;
    }
    if (spec.moreLandsThanYou) {
        // The player must control more lands than the source's controller. An unreadable board is Unknown, never a
        // silent No: the resolve is refused with the reason instead of dropping the target.
        const std::optional<bool> more =
            library ? serverrules::controlsMoreLandsThanYou(*library, player, caster) : std::nullopt;
        if (!more) {
            reason = QStringLiteral("can't read the land counts of %1 and you; resolve it by hand")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Unknown;
        }
        if (!*more) {
            reason = QStringLiteral("%1 does not control more lands than you")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.moreLifeThanYou) {
        // AFTER-STACK `Player.hasMoreLife`: the player's life total beats the source's controller's, as of
        // activation (Keeper of the Flame).
        if (player->getLifeTotal() <= caster->getLifeTotal()) {
            reason = QStringLiteral("%1 does not have more life than you")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    const rules::PlayerSpec compared = comparedPlayerOf(valid);
    if (compared.hasPlayerCompare()) {
        // The base is OpponentOf <reference> and the property compares a count with that reference. Only the
        // reference the picker can resolve (the offered trigger's player) is accepted by the parser.
        const Server_Player *reference = triggeredPlayerOf(targeting);
        if (!reference) {
            reason = QStringLiteral("can't tell which player the trigger is about; resolve it by hand");
            return Legality::Unknown;
        }
        if (compared.opponentsOnly && player == reference) {
            reason = QStringLiteral("this spell targets an opponent of the triggered player, not that player");
            return Legality::Illegal;
        }
        if (!library) {
            reason = QStringLiteral("can't read the counts this target compares; resolve it by hand");
            return Legality::Unknown;
        }
        const std::optional<bool> holds =
            serverrules::playerCompareHolds(*library, compared.compareCount, compared.compareFewer, player, reference);
        if (!holds) {
            reason = QStringLiteral("can't read the counts of %1 and the triggered player; resolve it by hand")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Unknown;
        }
        if (!*holds) {
            reason = QStringLiteral("%1 does not have the permanents, life, hand or graveyard the target requires")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.attackedWithCreaturesThisTurn) {
        // The player must have declared an attack with a creature this turn; the history keeps it per attacking
        // player (the same record the cast restriction reads).
        const auto history = player->getGame() ? player->getGame()->getTurnHistory() : nullptr;
        if (!history || history->attackedOpponentsByPlayer.value(player->getPlayerId()).isEmpty()) {
            reason = QStringLiteral("%1 did not attack with a creature this turn")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.lostLifeThisTurn) {
        // The player must have lost life this turn; the history keeps it per player. Without a history the answer
        // is Unknown, never a silent No.
        const auto history = player->getGame() ? player->getGame()->getTurnHistory() : nullptr;
        if (!history) {
            reason = QStringLiteral("can't read this turn's life loss; resolve it by hand");
            return Legality::Unknown;
        }
        if (history->lifeLost.value(player->getPlayerId(), 0) <= 0) {
            reason = QStringLiteral("%1 did not lose life this turn")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.wasDealtDamageThisTurn) {
        // The player must have been dealt damage this turn; the history keeps the total per player.
        const auto history = player->getGame() ? player->getGame()->getTurnHistory() : nullptr;
        if (!history) {
            reason = QStringLiteral("can't read this turn's damage; resolve it by hand");
            return Legality::Unknown;
        }
        if (history->damageTaken.value(player->getPlayerId(), 0) <= 0) {
            reason = QStringLiteral("%1 was not dealt damage this turn")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.dealtDamageBySource) {
        // The source itself must have dealt (combat) damage to the player this turn; the damage record names both.
        // Without the source or the history the answer is Unknown, never a silent No.
        const auto history = player->getGame() ? player->getGame()->getTurnHistory() : nullptr;
        // The source's zone count is the one it had when the ability went on the stack (CR 113.7a / 608.2b): the
        // damage record is keyed by that object, and a source that has left since is still the one that dealt it.
        const Server_Card *damager = targeting;
        int damagerZoneChanges = targeting ? targeting->getZoneChanges() : -1;
        if (targeting && targeting->isOfferedTrigger()) {
            damager = targeting->getOfferedTriggerSource();
            damagerZoneChanges = targeting->getOfferedSourceZoneChanges();
            if (!damager || damagerZoneChanges < 0) {
                damager = nullptr;
            }
        }
        if (!history || !damager) {
            reason = QStringLiteral("can't read the damage the source dealt this turn; resolve it by hand");
            return Legality::Unknown;
        }
        const auto key = qMakePair(damager->getSerial(), damagerZoneChanges);
        bool dealt = false;
        for (const rules::TurnDamageEvent &event : history->damageEvents) {
            if (event.amount > 0 && event.source == key && event.recipientPlayerId == player->getPlayerId() &&
                (!spec.dealtDamageBySourceCombat || event.combat)) {
                dealt = true;
                break;
            }
        }
        if (!dealt && history->damageTruncated) {
            reason = QStringLiteral("this turn's damage record is incomplete; resolve it by hand");
            return Legality::Unknown;
        }
        if (!dealt) {
            reason = QStringLiteral("%1 was not dealt damage by the source this turn")
                         .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Illegal;
        }
    }
    if (spec.notTriggeredActivator) {
        // `Player.!TriggeredActivator` (The Lord of Pain): another player than the one who activated the trigger.
        // The offer's record names the activator; without it the answer is Unknown, never a silent Yes.
        const int activator = targeting && targeting->isOfferedTrigger() ? targeting->getOfferedEvent().activator : -1;
        if (activator < 0) {
            reason = QStringLiteral("can't tell who activated the trigger; resolve it by hand");
            return Legality::Unknown;
        }
        if (player->getPlayerId() == activator) {
            reason = QStringLiteral("this spell targets another player, not the one who activated the trigger");
            return Legality::Illegal;
        }
    }
    if (spec.notCardOwner && targeting) {
        // `Player.!CardOwner` (Crown of Doom): another player than the source card's owner. An offered trigger or
        // activated ability is a token on the stack: it carries neither the owner nor the annotation, so the owner
        // is read from the permanent it came from.
        const Server_Card *ownerSource =
            targeting->getOfferedTriggerSource() ? targeting->getOfferedTriggerSource() : targeting;
        Server_Player *holder =
            ownerSource->getZone() ? qobject_cast<Server_Player *>(ownerSource->getZone()->getPlayer()) : nullptr;
        Server_Player *owner = nullptr;
        if (holder && player->getGame()) {
            effectsupport::findOwner(player->getGame(), ownerSource, holder, owner);
        }
        if (!owner) {
            reason = QStringLiteral("can't tell who owns the source card; resolve it by hand");
            return Legality::Unknown;
        }
        if (player == owner) {
            reason = QStringLiteral("this spell targets a player other than its owner");
            return Legality::Illegal;
        }
    }
    if (spec.notEnchantedBy) {
        // `Player.!EnchantedBy` (Curse of Surveillance): another player than the one the source Aura enchants
        // ("target players other than that player"), not every player some Aura is attached to. The Aura a token
        // came from carries the attachment; the token itself does not.
        if (!targeting) {
            reason = QStringLiteral("can't tell which player the source Aura enchants; resolve it by hand");
            return Legality::Unknown;
        }
        const Server_Card *aura = targeting;
        if (aura->getEnchantedPlayerId() < 0 && aura->getOfferedTriggerSource()) {
            aura = aura->getOfferedTriggerSource();
        }
        if (aura->getEnchantedPlayerId() == player->getPlayerId()) {
            reason = QStringLiteral("this spell targets a player other than the enchanted one");
            return Legality::Illegal;
        }
    }
    if (library && targeting) {
        // CANT-TARGET: a `Mode$ CantTarget` static on the board names this player.
        reason = serverrules::cantTargetPlayerRefusal(player->getGame(), *library, caster, targeting, player);
        if (!reason.isEmpty()) {
            return Legality::Illegal;
        }
    }
    return Legality::Legal;
}

/// Whether @p card can be targeted by a spell with @p spec (written as @p valid): it must be on a live
/// player's battlefield, match the selector and not have Shroud or (for opponents) Hexproof. Fills
/// @p reason when not. @p controller receives whose battlefield it is on, when known. A handler that accepts
/// cards in other zones (EffectHandler::targetZones) passes them in @p otherZones; those cards go through the same
/// selector but not the battlefield-only keyword checks.
Legality cardTargetLegality(const rules::CardScriptLibrary &library,
                            const Server_Player *caster,
                            const rules::TargetSpec &spec,
                            const QString &valid,
                            const Server_Card *card,
                            Server_Player *&controller,
                            QString &reason,
                            const Server_Card *source,
                            const QStringList &otherZones,
                            const Server_Card *targeting,
                            std::optional<int> xValue,
                            bool allowStackAbilities,
                            Server_Player *parentTargetController)
{
    Server_CardZone *zone = card->getZone();
    const bool onBattlefield = zone && zone->getName() == QLatin1String(ZoneNames::TABLE);
    // TGTZONE: a non-empty zone list is exhaustive; a link that picks its target in a graveyard doesn't take the
    // battlefield (an empty list is the default: the battlefield only).
    const bool battlefieldAllowed = otherZones.isEmpty() || otherZones.contains(QLatin1String(ZoneNames::TABLE));
    if (!zone || (onBattlefield && !battlefieldAllowed) || (!onBattlefield && !otherZones.contains(zone->getName()))) {
        reason = onBattlefield || !zone || otherZones.isEmpty()
                     ? QStringLiteral("%1 is not on the battlefield").arg(nameOf(card))
                     : QStringLiteral("%1 is not in the zone this spell targets").arg(nameOf(card));
        return Legality::Illegal;
    }
    if (onBattlefield && !serverrules::exists(card)) {
        reason = QStringLiteral("%1 is phased out").arg(nameOf(card)); // PHASING: it can't be targeted
        return Legality::Illegal;
    }
    // S1a1: a `TgtZone$ Stack` target is another spell: not the spell itself, and not an ability token. A
    // CopySpellAbility may target an ability token (TargetType$ Triggered/Activated), so it allows them.
    if (zone->getName() == QLatin1String(ZoneNames::STACK)) {
        if (card == targeting) {
            reason = QStringLiteral("%1 can't target itself").arg(nameOf(card));
            return Legality::Illegal;
        }
        if ((card->isOfferedTrigger() || card->isOfferedAbility()) && !allowStackAbilities) {
            reason = QStringLiteral("%1 is an ability, not a spell").arg(nameOf(card));
            return Legality::Illegal;
        }
    }
    controller = dynamic_cast<Server_Player *>(zone->getPlayer());
    if (!controller || controller->getConceded()) {
        reason = QStringLiteral("the controller of %1 has left the game; resolve it by hand").arg(nameOf(card));
        return Legality::Unknown;
    }
    const bool needKw = !spec.cards.keywordsRead().isEmpty();
    rules::CardFacts facts =
        factsOf(library, card, controller == caster, source && card == source, false, source, needKw);
    if (!onBattlefield) {
        facts.ownerKnown = true; // every non-battlefield zone (graveyard, exile, ...) belongs to its owner
        facts.youOwn = controller == caster;
    }
    facts.xValue = xValue;
    effectsupport::applyTriggeredTargetFacts(facts, targeting, controller->getPlayerId());
    // `ControlledBy NextOpponentToYourLeft` / `ChoosingPlayer` / `DelayTriggerRemembered` read the table, not the card.
    effectsupport::applyTargetPlayerRefFacts(facts, caster ? caster->getGame() : nullptr,
                                             caster && caster->getGame() ? serverrules::livePlayers(caster->getGame())
                                                                         : QList<Server_Player *>(),
                                             caster, targeting, controller);
    if (parentTargetController) {
        facts.targetedControllerKnown = true;
        facts.controlledByTargetedController = controller == parentTargetController;
        facts.targetedOrControllerKnown = true;
        facts.controlledByTargetedOrController = controller == parentTargetController;
    }
    if (onBattlefield && caster && caster->getGame()) {
        // J5c: `blockingSource` / `blockedBySource` read the source's combat entry; unknown until blocks are settled.
        // TGT-SAC-SOURCE: the attacking forms read the caster, so they stay answerable after a cost sacrificed the
        // source (fillCombatRelations leaves the source-relative facts unknown without it).
        // COMBAT-SAC-SOURCE: the block relations copied onto the ability before its cost was paid stand in for the
        // source's entry once it is gone.
        const CombatBlockSnapshot *snapshot = nullptr;
        if (targeting) {
            const std::optional<CombatBlockSnapshot> &stored = targeting->getCombatBlockSnapshot();
            snapshot = stored ? &*stored : nullptr;
        }
        serverrules::fillCombatRelations(facts, card, source, nullptr, caster->getGame()->getCombat(), caster, nullptr,
                                         snapshot);
    }
    const rules::Match m = spec.cards.matches(facts);
    if (m == rules::Match::No) {
        reason = QStringLiteral("%1 is not a legal target (%2)").arg(nameOf(card), valid);
        return Legality::Illegal;
    }
    if (m == rules::Match::Unknown) {
        reason = QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid);
        return Legality::Unknown;
    }
    // CANT-TARGET: a `Mode$ CantTarget` static on the board names this card (any zone the static affects).
    reason = serverrules::cantTargetCardRefusal(controller->getGame(), library, caster, targeting, card);
    if (!reason.isEmpty()) {
        return Legality::Illegal;
    }
    // Shroud, Hexproof and Hexproof from a quality, printed or granted. Ward is not a restriction: it triggers.
    if (onBattlefield) {
        switch (targetKeywordVerdict(library, card, controller, caster, targeting, reason)) {
            case TargetKeywordVerdict::Blocked:
                return Legality::Illegal;
            case TargetKeywordVerdict::Unknown:
                return Legality::Unknown;
            case TargetKeywordVerdict::Allowed:
                break;
        }
    }
    return Legality::Legal;
}

/// The card's own script says it can't be countered, unconditionally: `K:CantBeCountered` or `R:Event$ Counter |
/// ValidCard$ Card.Self` (Abrupt Decay). A conditional line, a permanent's grant (Rhythm of the Wild) and an Effect's
/// are judged when the counter resolves (counterShieldMatch), not when the target is picked (CR 101.2).
bool cantBeCountered(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    // A permanent's "spells you control can't be countered" grant is not a targeting restriction: the counterspell
    // may target the spell and simply does nothing (counterShieldMatch judges it when it resolves).
    const rules::CardFace *face = card->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, card);
    if (!face) {
        return false;
    }
    for (const QString &keyword : face->keywords) {
        if (keyword.section(QLatin1Char(':'), 0, 0).trimmed() == QLatin1String("CantBeCountered")) {
            return true;
        }
    }
    for (const rules::ScriptAbility &r : face->replacements) {
        // A conditional line ("if X is 5 or more") is judged when the counter resolves, not when the target is
        // picked (CR 101.2): counterShieldMatch reads it there.
        if (r.api == QLatin1String("Counter") &&
            rules::ResolveTargetsLinkSpec(r).validCard().trimmed() == QLatin1String("Card.Self") &&
            !rules::cachedReplacementSpec(*face, r).counterGrant().condition.conditional) {
            return true;
        }
    }
    return false;
}

} // namespace resolveinternal

namespace
{

/// A2: whether one of the TargetType$ terms in @p kinds takes a stack object of @p kind, which is the counterspell
/// caster's own when @p youCtrl. A spell is also judged against the term's card words with @p facts. Legal when a term
/// takes it, Illegal when none does, Unknown when only an unreadable card word stood in the way.
Legality counterKindLegality(const rules::CounterKinds &kinds,
                             rules::CounterKinds::Kind kind,
                             bool youCtrl,
                             const rules::CardFacts *facts)
{
    bool unknown = false;
    for (const rules::CounterKinds::Term &term : kinds.terms) {
        if (term.kind != kind || (term.ctrl == rules::CounterKinds::Ctrl::You && !youCtrl) ||
            (term.ctrl == rules::CounterKinds::Ctrl::NotYou && youCtrl)) {
            continue;
        }
        if (term.hasSelector) {
            const rules::Match m = facts ? term.selector.matches(*facts) : rules::Match::Unknown;
            if (m == rules::Match::No) {
                continue;
            }
            if (m == rules::Match::Unknown) {
                unknown = true;
                continue;
            }
        }
        return Legality::Legal;
    }
    return unknown ? Legality::Unknown : Legality::Illegal;
}

} // namespace

namespace resolveinternal
{

/// Whether @p card can be countered by the counterspell @p source (which @p caster cast), written as @p valid:
/// it must be a spell on a live player's stack other than @p source, match the selector and be counterable.
/// Fills @p reason when not. @p controller receives whose stack it is on, when known.
Legality stackTargetLegality(const rules::CardScriptLibrary &library,
                             const Server_Player *caster,
                             const rules::TargetSpec &spec,
                             const QString &valid,
                             const Server_Card *card,
                             const Server_Card *source,
                             Server_Player *&controller,
                             QString &reason,
                             std::optional<int> xValue,
                             const rules::CounterKinds *kinds)
{
    Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK)) {
        reason = QStringLiteral("%1 is not on the stack").arg(nameOf(card));
        return Legality::Illegal;
    }
    if (card == source) {
        reason = QStringLiteral("%1 can't counter itself").arg(nameOf(card));
        return Legality::Illegal;
    }
    controller = dynamic_cast<Server_Player *>(zone->getPlayer());
    if (!controller || controller->getConceded()) {
        reason = QStringLiteral("the controller of %1 has left the game; resolve it by hand").arg(nameOf(card));
        return Legality::Unknown;
    }
    if (card->isOfferedTrigger()) {
        // An ability token on the stack (CR 701.6a): countered when TargetType$ names its kind. Only real triggered
        // abilities are told apart: a printed trigger (index below kReadAheadOffer), a Saga chapter (CR 715.2b, a
        // triggered ability; its token holds the Saga on the battlefield, so the final-chapter
        // sacrifice follows from the SBA check), Ward (CR 702.21a) and a trigger that another card, or the effect that
        // copied the permanent, gave it (kGrantedTriggerOffer). Everything else the server offers is no stack object
        // the rules know and stays manual: the read-ahead choice (kReadAheadOffer) and the lore counter (kLoreOffer)
        // are replacement/turn-based steps, not triggers (CR 715.3a-c, 702.155b), and the immediate, attack-cost,
        // cycling and effect offers (90000 and up) are server conveniences.
        const bool activated = card->isOfferedAbility();
        const int trigger = card->getOfferedTrigger();
        const bool plainTrigger = (trigger >= 0 && trigger < rules::kReadAheadOffer) ||
                                  (trigger >= rules::kChapterOfferBase && trigger < rules::kTypeCyclingOfferBase) ||
                                  rules::isWardOffer(trigger) || trigger == rules::kGrantedTriggerOffer;
        if (!activated && !plainTrigger) {
            reason = QStringLiteral("can't tell what kind of ability %1 is; resolve it by hand").arg(nameOf(card));
            return Legality::Unknown;
        }
        if (!kinds ||
            counterKindLegality(*kinds,
                                activated ? rules::CounterKinds::Kind::Activated : rules::CounterKinds::Kind::Triggered,
                                controller == caster, nullptr) != Legality::Legal) {
            reason = QStringLiteral("%1 is %2 ability, which this spell can't counter")
                         .arg(nameOf(card), activated ? QStringLiteral("an activated") : QStringLiteral("a triggered"));
            return Legality::Illegal;
        }
        // ValidTgts$ describes the ability's source (Rust: an artifact's ability).
        const Server_Card *abilitySource = card->getOfferedTriggerSource();
        if (!abilitySource) {
            bool anySource = !spec.cardTerms.isEmpty();
            for (const QString &term : spec.cardTerms) {
                anySource = anySource && (term == QLatin1String("Card") || term == QLatin1String("Emblem"));
            }
            if (!anySource) {
                reason = QStringLiteral("the source of %1 is gone, so %2 can't be checked; resolve it by hand")
                             .arg(nameOf(card), valid);
                return Legality::Unknown;
            }
            return Legality::Legal;
        }
        const rules::Match sourceMatch =
            spec.cards.matches(factsOf(library, abilitySource, controller == caster, false));
        if (sourceMatch == rules::Match::No) {
            reason = QStringLiteral("%1 is not a legal target (%2)").arg(nameOf(card), valid);
            return Legality::Illegal;
        }
        if (sourceMatch == rules::Match::Unknown) {
            reason = QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid);
            return Legality::Unknown;
        }
        return Legality::Legal;
    }
    if (kinds && !kinds->spell) {
        reason = QStringLiteral("%1 is a spell, which this ability can't counter").arg(nameOf(card));
        return Legality::Illegal;
    }
    rules::CardFacts facts = factsOf(library, card, controller == caster, false);
    facts.xValue = xValue;
    if (kinds) {
        // A2: Spell.nonCreature, Spell.OppCtrl, ... narrow which spells a term takes.
        const Legality kindLegality =
            counterKindLegality(*kinds, rules::CounterKinds::Kind::Spell, controller == caster, &facts);
        if (kindLegality == Legality::Illegal) {
            reason = QStringLiteral("%1 is a spell this ability can't counter (TargetType$)").arg(nameOf(card));
            return Legality::Illegal;
        }
        if (kindLegality == Legality::Unknown) {
            reason = QStringLiteral("can't tell whether %1 is a spell this ability can counter; resolve it by hand")
                         .arg(nameOf(card));
            return Legality::Unknown;
        }
    }
    const rules::Match m = spec.cards.matches(facts);
    if (m == rules::Match::No) {
        reason = QStringLiteral("%1 is not a legal target (%2)").arg(nameOf(card), valid);
        return Legality::Illegal;
    }
    if (m == rules::Match::Unknown) {
        reason = QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid);
        return Legality::Unknown;
    }
    if (cantBeCountered(library, card)) {
        reason = QStringLiteral("%1 can't be countered").arg(nameOf(card));
        return Legality::Illegal;
    }
    return Legality::Legal;
}

/// The arrows the caster drew from @p spell. Another player's arrow from it is only a pointer, never a target; a spell
/// that changes controller hands its arrows to the new one (ControlSpellEffect).
QList<Server_Arrow *> arrowsFrom(Server_Player *caster, const Server_Card *spell)
{
    QList<Server_Arrow *> arrows;
    for (Server_Arrow *arrow : caster->getArrows()) {
        if (arrow->getStartCard() == spell) {
            arrows.append(arrow);
        }
    }
    return arrows;
}

} // namespace resolveinternal

namespace
{

/// t8-644: the APIs that read `TargetValidTargeting$` to narrow a stack object target (Counter, ChangeZone from the
/// stack, CopySpellAbility, ControlSpell).
bool readsTargetValidTargeting(const QString &api)
{
    return api == QLatin1String("Counter") || api == QLatin1String("ChangeZone") ||
           api == QLatin1String("CopySpellAbility") || api == QLatin1String("ControlSpell");
}

/// `TargetValidTargeting$` of a Counter link: the countered @p spell (on @p controller's stack) must have at least one
/// arrow at a player or card the filter names, judged from @p caster's side ("you" is the counterspell's caster). A
/// trailing `inRealZoneBattlefield` needs the targeted card on the battlefield. Legal when the link has no filter.
struct TargetingFilter
{
    QList<rules::ValidSelector::PlayerWord> players;
    struct CardAlt
    {
        rules::ValidSelector selector;
        bool battlefield;
    };
    QList<CardAlt> alternatives;
    bool supported = true;
};

TargetingFilter parseTargetingFilter(const QString &filter)
{
    TargetingFilter parsed;
    for (const QString &raw : rules::splitTrimmed(filter, QLatin1Char(','))) {
        QString part = raw;
        const auto word = rules::ValidSelector::parsePlayerWord(part);
        if (word != rules::ValidSelector::PlayerWord::None) {
            parsed.players.append(word);
            continue;
        }
        const QString zoneProp = QStringLiteral("inRealZoneBattlefield");
        bool battlefield = false;
        for (const QString &sep : {QStringLiteral("+"), QStringLiteral(".")}) {
            if (part.endsWith(sep + zoneProp)) {
                part.chop(zoneProp.size() + 1);
                battlefield = true;
            }
        }
        if (part.isEmpty() || part == QLatin1String("*")) {
            part = QStringLiteral("Card");
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(part);
        if (!selector.isSupported()) {
            parsed.supported = false;
        }
        parsed.alternatives.append({selector, battlefield});
    }
    return parsed;
}

Legality targetValidTargetingLegality(const rules::CardScriptLibrary &library,
                                      const Server_Player *caster,
                                      const rules::ScriptAbility &link,
                                      const Server_Card *spell,
                                      Server_Player *controller,
                                      QString &reason)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const QString filter = linkSpec.targetValidTargeting().trimmed();
    if (filter.isEmpty() || !controller) {
        return Legality::Legal;
    }
    const TargetingFilter parsed = parseTargetingFilter(filter);
    bool sawArrow = false;
    bool unknown = false;
    for (const Server_Arrow *arrow : controller->getArrows()) {
        if (arrow->getStartCard() != spell) {
            continue;
        }
        sawArrow = true;
        if (const auto *player = dynamic_cast<const Server_Player *>(arrow->getTargetItem())) {
            if (rules::ChangeTargetsSpec::playerAdmitted(parsed.players, player == caster)) {
                return Legality::Legal;
            }
            continue;
        }
        const auto *target = dynamic_cast<const Server_Card *>(arrow->getTargetItem());
        if (!target || !target->getZone()) {
            unknown = true;
            continue;
        }
        const bool onTable = target->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        if (onTable && !serverrules::exists(target)) {
            continue; // PHASING: phased-out permanents don't count as targeted on the battlefield
        }
        const bool youControl = target->getZone()->getPlayer() == caster;
        rules::CardFacts facts = factsOf(library, target, youControl, false);
        if (!onTable) {
            facts.offBattlefield = true;
            facts.ownerKnown = true;
            facts.youOwn = target->getZone()->getPlayer() == caster;
        }
        for (const TargetingFilter::CardAlt &alt : parsed.alternatives) {
            if (alt.battlefield && !onTable) {
                continue;
            }
            const rules::Match m = alt.selector.matches(facts);
            if (m == rules::Match::Yes) {
                return Legality::Legal;
            }
            unknown = unknown || m == rules::Match::Unknown;
        }
    }
    if (unknown) {
        reason = QStringLiteral("can't tell whether %1 targets %2; resolve it by hand").arg(nameOf(spell), filter);
        return Legality::Unknown;
    }
    reason = sawArrow ? QStringLiteral("%1 doesn't target %2").arg(nameOf(spell), filter)
                      : QStringLiteral("%1 has no target").arg(nameOf(spell));
    return Legality::Illegal;
}

} // namespace

namespace resolveinternal
{

/// A targeted link that also acts on its own permanent: `Defined$ Self & Targeted` (PutCounter, Phases), a Pump or a
/// ChangeZone with `ThisDefinedAndTgts$ Self` (or ParentTarget, which names the parent link's target instead).
/// "This and up to one target" acts on the permanent when no target was chosen.
bool namesItselfBesideTargets(const rules::ScriptAbility &link)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (link.api == QLatin1String("Effect")) {
        // `RememberObjects$ Self & Targeted` with "up to one" target: the effect still remembers its own permanent.
        QStringList parts = rules::splitTrimmed(linkSpec.rememberObjects(), QLatin1Char('&'), Qt::KeepEmptyParts);
        return parts.contains(QStringLiteral("Self")) && parts.contains(QStringLiteral("Targeted")) &&
               linkSpec.targetMin().trimmed() == QLatin1String("0");
    }
    if (link.api == QLatin1String("Pump") || link.api == QLatin1String("ChangeZone")) {
        const QString defined = linkSpec.thisDefinedAndTgts().trimmed();
        return defined == QLatin1String("Self") || defined == QLatin1String("ParentTarget");
    }
    return (link.api == QLatin1String("PutCounter") || link.api == QLatin1String("Phases")) &&
           rules::DefinedSpec::parse(linkSpec.defined().trimmed()).kind == rules::DefinedSpec::Combined;
}

/// The built-in effects that act on every target of a link with several arrows.
bool isMultiTargetBuiltin(const QString &api)
{
    return api == QLatin1String("DealDamage") || api == QLatin1String("Destroy") ||
           api == QLatin1String("ChangeZone") || api == QLatin1String("Pump") || api == QLatin1String("PutCounter") ||
           api == QLatin1String("RemoveCounter") || api == QLatin1String("Draw") || api == QLatin1String("GainLife") ||
           api == QLatin1String("LoseLife") || api == QLatin1String("Mill") || api == QLatin1String("Discard") ||
           api == QLatin1String("Counter");
}

/// The range of targets @p link takes: `TargetMin$` (default 1) and `TargetMax$` (default 1), as the rules
/// layer accepts them (plain integers, or amounts the caller works out when the spell resolves and passes as
/// @p minOverride / @p maxOverride; -1 means "read the plain integer").
void targetRange(const rules::ScriptAbility &link, int &min, int &max, int maxOverride, int minOverride)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    max = 1;
    min = 1;
    bool ok = false;
    if (maxOverride >= 0) {
        max = maxOverride; // TargetMax$ X, worked out by the caller when the spell resolves; 0 is a real answer
    } else if (const int n = linkSpec.targetMax().trimmed().toInt(&ok); ok && n >= 1) {
        max = n;
    }
    if (minOverride >= 0) {
        min = minOverride; // TargetMin$ X likewise
    } else if (const int n = linkSpec.targetMin().trimmed().toInt(&ok); ok && n >= 0) {
        min = n;
    }
    min = qMin(min, max);
}

/// CR 601.2c: a target count that counts the corrupted opponents (`TargetMax$ OneEach` with
/// `PlayerCountOpponents$HasPropertyIsCorrupted`) is fixed as the spell is cast. Answered from the cast-time snapshot
/// (the players the spell's own `Static$ True` cast line remembered with `RememberObjects$ Opponent.IsCorrupted`),
/// never from the board at resolve. Unset for any other amount, a spell with no snapshot, or a trigger or ability.
std::optional<int> castCorruptedTargetCount(const Server_Card *spell,
                                            const rules::ScriptAbility &link,
                                            const QString &key,
                                            const QMap<QString, QString> &svars)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (!spell || spell->isOfferedTrigger() || spell->isOfferedAbility()) {
        return std::nullopt;
    }
    const std::optional<QString> set =
        rules::CountExpr::parseAmount(linkSpec.named(key).trimmed(), svars).corruptedPlayerSet();
    if (set != QLatin1String("Opponents")) {
        return std::nullopt;
    }
    if (!spell->isRememberedKnown()) {
        // CR 707.10: a copy of the spell was never cast, so no opponent was corrupted "as it was cast" and it adds no
        // such target. A spell with no snapshot that is no copy stays unanswered.
        return spell->getDestroyOnZoneChange() ? std::optional<int>(0) : std::nullopt;
    }
    bool snapshotted = false;
    for (const QString &line : svars) {
        const rules::ScriptAbility each = rules::ScriptAbility::parse(line);
        snapshotted = snapshotted ||
                      (each.api == QLatin1String("Bookkeeping") &&
                       rules::PlayerSpec::parse(rules::ResolveTargetsLinkSpec(each).rememberObjects().trimmed()).kind ==
                           rules::PlayerSpec::Kind::IsCorrupted);
    }
    return snapshotted ? std::optional<int>(spell->getRememberedPlayers().size()) : std::nullopt;
}

bool hasComputableX(const QMap<QString, QString> &svars)
{
    return svars.contains(QStringLiteral("X")) &&
           rules::CountExpr::parseAmount(QStringLiteral("X"), svars).isSupported();
}

/// Reads what one arrow points at, for @p link. Sets @p reasonOut when not Legal.
/// A Token link whose TokenOwner$ is the chain's targeted player (`Targeted`, `ThisTargetedPlayer`, `TargetedAndYou`)
/// may carry the ValidTgts$ that player comes from, and so may one whose computed TokenAmount$ / TokenPower$ /
/// TokenToughness$ counts the target (`Count$Valid Creature.TargetedPlayerCtrl`).
bool tokenOwnerReadsTarget(const rules::ScriptAbility &link, const QMap<QString, QString> *svars)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    // The parsed owner, not the raw TokenOwner$: a players-only ValidTgts with no TokenOwner (or the bare `Opponent`)
    // names the target as the owner (Rootcast Apprenticeship, Questing Phelddagrif).
    const rules::PlayerSpec::Kind kind = rules::TokenEffect::parse(link, svars).owner.kind;
    if (kind == rules::PlayerSpec::Kind::TargetedPlayer || kind == rules::PlayerSpec::Kind::TargetedAndYou ||
        // `NonTargeted` is every player but this link's target.
        kind == rules::PlayerSpec::Kind::NotTargetedPlayer) {
        return true;
    }
    for (const QString &key :
         {QStringLiteral("TokenAmount"), QStringLiteral("TokenPower"), QStringLiteral("TokenToughness")}) {
        if (rules::tokenParamReadsTarget(linkSpec.named(key), svars)) {
            return true;
        }
    }
    return false;
}

} // namespace resolveinternal

namespace
{

/// T5-TARGET-KEYS: `TargetsWithControllerProperty$`: the controller of the target must have the named property
/// (Drown in the Loch: the target's mana value is at most the cards in its controller's graveyard). Empty when the
/// target may be taken; the rules check keeps an unknown property manual before this.
QString controllerPropertyReason(const rules::CardScriptLibrary &library,
                                 const rules::ScriptAbility &link,
                                 Server_Player *caster,
                                 Server_Card *card,
                                 Server_Player *controller)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const rules::ControllerProperty property = rules::parseControllerProperty(linkSpec.targetsWithControllerProperty());
    if (property == rules::ControllerProperty::None) {
        return {};
    }
    if (!controller) {
        return QStringLiteral("can't tell who controls this target; resolve it by hand");
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, controller == caster);
    if (!facts.cmcKnown) {
        return QStringLiteral("can't tell the target's mana value; resolve it by hand");
    }
    const Server_CardZone *graveyard = controller->getZones().value(QLatin1String(ZoneNames::GRAVE));
    const int graveyardSize = graveyard ? int(graveyard->getCards().size()) : 0;
    if (!rules::controllerPropertyMatches(property, facts.cmc, graveyardSize)) {
        return QStringLiteral("the target's mana value must be at most the cards in its controller's graveyard; "
                              "change the arrow");
    }
    return {};
}

/// AFTER-STACK: `ValidAfterStack$ Ability.IsTargeting <selector>` of @p link, for a player arrow of @p spell. The
/// target must also satisfy the selector against @p caster as of activation (Keeper of the Flame: an opponent with
/// more life than you). @p svars is the face's SVar map when the caller has it; the counted forms work out their
/// amount from it (or from the spell's face).
Legality afterStackTargetLegality(const rules::CardScriptLibrary &library,
                                  const rules::ScriptAbility &link,
                                  const QMap<QString, QString> *svars,
                                  Server_Player *caster,
                                  Server_Player *player,
                                  const Server_Card *spell,
                                  QString &reasonOut)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (!linkSpec.hasValidAfterStack()) {
        return Legality::Legal;
    }
    QMap<QString, QString> ownSvars;
    if (!svars && spell) {
        const FaceChoice lookup = chooseFace(library, spell);
        if (lookup.script && lookup.face >= 0) {
            ownSvars = lookup.script->faces[lookup.face].svars;
            svars = &ownSvars;
        }
    }
    const rules::AfterStackTargets after = rules::AfterStackTargets::parse(linkSpec.validAfterStack(), svars);
    if (!after.written || !after.isSupported()) {
        return Legality::Legal; // the support check keeps a script with such a form manual
    }
    // The selector's player base (`Player` / `Opponent`) restricts the target on its own, for the counted forms too:
    // an `Opponent.HasCardsInHand_...` never admits the caster.
    if (after.spec.players != rules::TargetSpec::None) {
        const Legality base =
            playerTargetLegality(after.spec, linkSpec.validAfterStack(), caster, player, reasonOut, &library, spell);
        if (base != Legality::Legal) {
            return base;
        }
    }
    if (after.compare == rules::PlayerSpec::CountCompare::None) {
        return Legality::Legal;
    }
    // The counted forms: the amount (an SVar such as Y) is worked out from the board as the target is picked.
    EffectPlanContext ctx;
    ctx.game = caster ? caster->getGame() : nullptr;
    ctx.caster = caster;
    ctx.library = &library;
    ctx.spell = const_cast<Server_Card *>(spell);
    ctx.svars = svars;
    // boardFor() fills your hand and graveyard by walking the players: without them a `Count$ValidHand` /
    // `Count$ValidGraveyard` amount counts an empty board (Keeper of the Mind's Y could not be worked out).
    ctx.players = ctx.game ? livePlayers(ctx.game) : QList<Server_Player *>();

    int amount = 0;
    if (!effectsupport::evalAmount(after.amount, ctx, &amount)) {
        reasonOut = QStringLiteral("can't work out %1; resolve it by hand").arg(after.amount);
        return Legality::Unknown;
    }
    const bool graveyard = after.counted == rules::AfterStackTargets::Counted::Graveyard;
    const Server_CardZone *zone = player->getZones().value(graveyard ? QString::fromLatin1(ZoneNames::GRAVE)
                                                                     : QString::fromLatin1(ZoneNames::HAND));
    int matched = 0;
    for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
        const rules::CardFacts facts =
            serverrules::factsOf(library, card, graveyard ? false : player == caster, false, false, nullptr, false);
        const rules::Match match = after.selector.matches(facts);
        if (match == rules::Match::Unknown) {
            reasonOut = QStringLiteral("can't tell which cards %1 has; resolve it by hand")
                            .arg(QString::fromStdString(player->getUserInfo()->name()));
            return Legality::Unknown;
        }
        matched += match == rules::Match::Yes ? 1 : 0;
    }
    bool holds = true;
    switch (after.compare) {
        case rules::PlayerSpec::CountCompare::AtLeast:
            holds = matched >= amount;
            break;
        case rules::PlayerSpec::CountCompare::AtMost:
            holds = matched <= amount;
            break;
        case rules::PlayerSpec::CountCompare::Exactly:
            holds = matched == amount;
            break;
        case rules::PlayerSpec::CountCompare::None:
            break;
    }
    if (!holds) {
        reasonOut = QStringLiteral("%1 does not have the cards this target requires")
                        .arg(QString::fromStdString(player->getUserInfo()->name()));
        return Legality::Illegal;
    }
    return Legality::Legal;
}

/// `TargetType$ Spell.YouCtrl` / `Spell.OppCtrl` on a ChangeZone off the stack (Smirking Spelljacker): the targeted
/// spell must be controlled by the caster (or by an opponent). A plain `Spell` has no controller filter here, and the
/// counter family reads its own TargetType. Empty when the spell may be taken.
QString changeZoneStackTypeReason(const rules::ScriptAbility &link,
                                  const Server_Player *caster,
                                  const Server_Card *card,
                                  const Server_Player *controller)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (link.api != QLatin1String("ChangeZone") || !card || !card->getZone() ||
        card->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
        return {};
    }
    const QString type = linkSpec.targetType().trimmed();
    const bool youCtrl = type == QLatin1String("Spell.YouCtrl");
    const bool oppCtrl = type == QLatin1String("Spell.OppCtrl");
    if (!youCtrl && !oppCtrl) {
        return {};
    }
    if (!controller) {
        return QStringLiteral("can't tell who controls %1; resolve it by hand").arg(nameOf(card));
    }
    if ((youCtrl && controller != caster) || (oppCtrl && controller == caster)) {
        return QStringLiteral("%1 is controlled by the wrong player").arg(nameOf(card));
    }
    return {};
}

/// T5-TARGET-KEYS: a handler that answers the valid-target query (ZoneHandler does for every ChangeZone off the
/// stack) lists the stack objects matching its own target selector; the shared filters are applied here, once, so a
/// handler never offers an object the drawn-arrow check (readTarget) would drop. Only the stack entries are judged:
/// `TargetValidTargeting$` (ChangeZone, CopySpellAbility) and `TargetType$ Spell.YouCtrl/OppCtrl` (ChangeZone).
void filterHandledStackTargets(const rules::ScriptAbility &link,
                               const EffectPlanContext &ctx,
                               Response_ValidTargets &out)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const bool targeting = linkSpec.hasTargetValidTargeting() &&
                           (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("CopySpellAbility") ||
                            link.api == QLatin1String("ControlSpell"));
    const bool controllerType =
        link.api == QLatin1String("ChangeZone") && (linkSpec.targetType().trimmed() == QLatin1String("Spell.YouCtrl") ||
                                                    linkSpec.targetType().trimmed() == QLatin1String("Spell.OppCtrl"));
    if (!targeting && !controllerType) {
        return;
    }
    auto filter = [&](auto *refs) {
        for (int i = int(refs->size()) - 1; i >= 0; --i) {
            const auto &ref = refs->Get(i);
            if (QString::fromStdString(ref.zone()) != QLatin1String(ZoneNames::STACK)) {
                continue;
            }
            Server_Player *controller = findLivePlayer(ctx.game, ref.player_id());
            Server_CardZone *stack = controller ? controller->getZones().value(ZoneNames::STACK) : nullptr;
            Server_Card *card = nullptr;
            for (Server_Card *each : stack ? stack->getCards() : QList<Server_Card *>()) {
                if (each->getId() == ref.card_id()) {
                    card = each;
                    break;
                }
            }
            if (!card) {
                continue;
            }
            QString ignored;
            const bool drop =
                (targeting && targetValidTargetingLegality(*ctx.library, ctx.caster, link, card, controller, ignored) ==
                                  Legality::Illegal) ||
                (controllerType && !changeZoneStackTypeReason(link, ctx.caster, card, controller).isEmpty());
            if (drop) {
                refs->DeleteSubrange(i, 1);
            }
        }
    };
    filter(out.mutable_legal_cards());
    filter(out.mutable_unknown_cards());
}

/// Whether @p link picks a stack object that has targets (`TargetType$ SpellAbility.numTargets GE1`, Wyll's Reversal):
/// a spell or an ability on the stack that someone has drawn an arrow from.
bool picksStackObjectWithTargets(const rules::ScriptAbility &link)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (link.api != QLatin1String("TargetOnly") || !linkSpec.hasTargetType()) {
        return false;
    }
    rules::StackTargetKinds::Options options;
    options.spellAbilityBase = true;
    options.minTargets = true;
    const rules::StackTargetKinds kinds = rules::StackTargetKinds::parse(linkSpec.targetType().trimmed(), options);
    if (!kinds.isSupported() || kinds.terms.isEmpty()) {
        return false;
    }
    // Only the plain shape script_support reads: a bare `SpellAbility.numTargets GE1` (a `TargetType$ Spell` pick
    // stays on the ordinary card legality).
    for (const rules::StackTargetKinds::Term &term : kinds.terms) {
        if (term.kind != rules::StackTargetKinds::Kind::Any || term.ctrl != rules::StackTargetKinds::Ctrl::Any ||
            term.hasSelector || term.singleTarget || term.minTargets != 1 ||
            term.targeting != rules::StackTargetKinds::Targeting::None) {
            return false;
        }
    }
    return true;
}

/// The legality of @p card as the stack object a link with `TargetType$ SpellAbility.numTargets GE1` picks: a spell or
/// an ability token other than @p spell that has at least one arrow. An ability token is judged by its source, the
/// way a counterspell reads it.
Legality stackObjectWithTargetsLegality(const rules::CardScriptLibrary &library,
                                        Server_Player *caster,
                                        const rules::TargetSpec &spec,
                                        const QString &valid,
                                        const Server_Card *card,
                                        const Server_Card *spell,
                                        const Server_Card *source,
                                        const QStringList &otherZones,
                                        Server_Player *&controller,
                                        QString &reason,
                                        std::optional<int> xValue)
{
    if (card->isOfferedTrigger() || card->isOfferedAbility()) {
        Server_CardZone *zone = card->getZone();
        if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK) || card == spell) {
            reason = QStringLiteral("%1 is not another object on the stack").arg(nameOf(card));
            return Legality::Illegal;
        }
        controller = dynamic_cast<Server_Player *>(zone->getPlayer());
        if (!controller || controller->getConceded()) {
            reason = QStringLiteral("the controller of %1 has left the game; resolve it by hand").arg(nameOf(card));
            return Legality::Unknown;
        }
        const Server_Card *abilitySource = card->getOfferedTriggerSource();
        if (abilitySource) {
            const rules::Match sourceMatch =
                spec.cards.matches(factsOf(library, abilitySource, controller == caster, false));
            if (sourceMatch == rules::Match::No) {
                reason = QStringLiteral("%1 is not a legal target (%2)").arg(nameOf(card), valid);
                return Legality::Illegal;
            }
            if (sourceMatch == rules::Match::Unknown) {
                reason = QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid);
                return Legality::Unknown;
            }
        } else {
            bool anySource = !spec.cardTerms.isEmpty();
            for (const QString &term : spec.cardTerms) {
                anySource = anySource && (term == QLatin1String("Card") || term == QLatin1String("Emblem"));
            }
            if (!anySource) {
                reason = QStringLiteral("the source of %1 is gone, so %2 can't be checked; resolve it by hand")
                             .arg(nameOf(card), valid);
                return Legality::Unknown;
            }
        }
    } else {
        const Legality legality = cardTargetLegality(library, caster, spec, valid, card, controller, reason, source,
                                                     otherZones, spell, xValue);
        if (legality != Legality::Legal) {
            return legality;
        }
    }
    if (!controller || arrowsFrom(controller, card).isEmpty()) {
        reason = QStringLiteral("%1 has no targets").arg(nameOf(card));
        return Legality::Illegal;
    }
    return Legality::Legal;
}

} // namespace

namespace resolveinternal
{

Legality readTarget(const rules::CardScriptLibrary &library,
                    Server_Player *caster,
                    const Server_Card *spell,
                    const Server_Card *source,
                    const rules::ScriptAbility &link,
                    const Server_Arrow *arrow,
                    Target &target,
                    const QStringList &otherZones,
                    QString &reasonOut,
                    bool allowX,
                    std::optional<int> xValue,
                    Server_Player *parentTargetController)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const QString valid = linkSpec.validTgts().trimmed();
    // SELX: with an X bound, Y and named-value stat tests are read too (`Creature.powerLTZ`), the same parse the
    // offered-trigger target list uses (collectLegalTargets).
    const rules::TargetSpec spec = rules::TargetSpec::parse(valid, allowX, true, allowX, allowX);
    Server_ArrowTarget *item = arrow->getTargetItem();
    if (auto *player = dynamic_cast<Server_Player *>(item)) {
        const Legality legality = playerTargetLegality(spec, valid, caster, player, reasonOut, &library, spell);
        if (legality != Legality::Legal) {
            return legality;
        }
        const Legality afterStack = afterStackTargetLegality(library, link, nullptr, caster, player, spell, reasonOut);
        if (afterStack != Legality::Legal) {
            return afterStack;
        }
        target.player = player;
        return Legality::Legal;
    }
    auto *card = dynamic_cast<Server_Card *>(item);
    if (!card) {
        reasonOut = QStringLiteral("can't tell what the arrow points at; resolve it by hand");
        return Legality::Unknown;
    }
    if (!spec.hasCards) {
        reasonOut = QStringLiteral("this spell can't target a card (%1)").arg(valid);
        return Legality::Illegal;
    }
    Server_Player *controller = nullptr;
    const rules::CounterKinds counterKinds = rules::CounterKinds::parse(linkSpec.targetType());
    const Legality legality =
        link.api == QLatin1String("Counter") ? stackTargetLegality(library, caster, spec, valid, card, spell,
                                                                   controller, reasonOut, xValue, &counterKinds)
        : picksStackObjectWithTargets(link)
            ? stackObjectWithTargetsLegality(library, caster, spec, valid, card, spell, source, otherZones, controller,
                                             reasonOut, xValue)
            : cardTargetLegality(
                  library, caster, spec, valid, card, controller, reasonOut, source, otherZones, spell, xValue,
                  link.api == QLatin1String("CopySpellAbility") || link.api == QLatin1String("ChangeTargets"),
                  parentTargetController);
    if (legality != Legality::Legal) {
        return legality;
    }
    if (linkSpec.hasTargetValidTargeting() && readsTargetValidTargeting(link.api)) {
        // T5-TARGET-KEYS: the targeted stack object must itself target what the filter names, judged from the
        // caster's side. Counter, ChangeZone (from the stack) and CopySpellAbility share the reader.
        const Legality targeting = targetValidTargetingLegality(library, caster, link, card, controller, reasonOut);
        if (targeting != Legality::Legal) {
            return targeting;
        }
    }
    if (linkSpec.hasTargetsWithControllerProperty()) {
        const QString propertyReason = controllerPropertyReason(library, link, caster, card, controller);
        if (!propertyReason.isEmpty()) {
            reasonOut = propertyReason;
            return Legality::Illegal;
        }
    }
    if (const QString typeReason = changeZoneStackTypeReason(link, caster, card, controller); !typeReason.isEmpty()) {
        reasonOut = typeReason;
        return Legality::Illegal;
    }
    target.card = card;
    target.controller = controller;
    target.zone = card->getZone()->getName();
    return Legality::Legal;
}

/// TargetUnique$ True ("another target"): the link may not take an object an earlier link of the same spell or
/// ability already targets.
bool wantsUniqueTargets(const rules::ScriptAbility &link)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    return linkSpec.targetUnique().trimmed() == QLatin1String("True");
}

} // namespace resolveinternal

namespace
{

bool sameTarget(const Target &a, const Target &b)
{
    return (a.card && a.card == b.card) || (a.player && a.player == b.player);
}

} // namespace

namespace resolveinternal
{

bool targetedEarlier(const Target &target, const QList<Target> &earlier)
{
    for (const Target &each : earlier) {
        if (sameTarget(target, each)) {
            return true;
        }
    }
    return false;
}

/// T5-TARGET-CONSTRAINTS: the targets a `TargetsAtRandom$ True` link takes: @p count picks from @p pool,
/// each at most once, with the server's RNG. The caller refuses when the RNG is missing.
QList<Target> pickRandomTargets(QList<Target> pool, int count)
{
    QList<Target> picked;
    for (int i = 0; i < count && !pool.isEmpty(); ++i) {
        picked.append(randompick::takeOne(pool));
    }
    return picked;
}

} // namespace resolveinternal

namespace
{

/// T5-TARGET-CONSTRAINTS: `TargetsWithoutSameCreatureType$ True`: no two arrows may name creatures that share a
/// creature type (Rivals' Duel: "choose two target creatures that share no creature types"). Reading a target's
/// creature types is a battlefield fact: a card whose types can't be read refuses, never passes.
QString sharedCreatureTypeReason(const rules::CardScriptLibrary &library,
                                 Server_Player *caster,
                                 const rules::ScriptAbility &link,
                                 const QList<Target> &targets)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (linkSpec.targetsWithoutSameCreatureType().trimmed() != QLatin1String("True") || targets.size() < 2) {
        return {};
    }
    QList<QPair<QStringList, bool>> seen; // creature subtypes, changeling
    for (const Target &each : targets) {
        if (!each.card || !each.controller) {
            return QStringLiteral("can't tell the creature types of one of the targets; resolve it by hand");
        }
        const rules::CardFacts facts = factsOf(library, each.card, each.controller == caster);
        if (!facts.typesKnown) {
            return QStringLiteral("can't tell the creature types of %1; resolve it by hand").arg(nameOf(each.card));
        }
        QStringList subtypes;
        for (const QString &word : facts.types) {
            if (!rules::isCardTypeWord(word) && rules::subtypeOwner(word) == QLatin1String("Creature")) {
                subtypes.append(word);
            }
        }
        seen.append({subtypes, facts.changeling});
    }
    for (int i = 0; i < seen.size(); ++i) {
        for (int j = i + 1; j < seen.size(); ++j) {
            const QStringList &a = seen.at(i).first;
            const QStringList &b = seen.at(j).first;
            const bool aAny = seen.at(i).second || !a.isEmpty();
            const bool bAny = seen.at(j).second || !b.isEmpty();
            if (!aAny || !bAny) {
                continue; // no creature type on one side: nothing can be shared
            }
            bool shares = seen.at(i).second || seen.at(j).second;
            for (const QString &type : a) {
                shares = shares || b.contains(type);
            }
            if (shares) {
                return QStringLiteral("this spell's targets must share no creature type; change an arrow");
            }
        }
    }
    return {};
}

/// T5-TARGET-CONSTRAINTS: `TargetsWithSameCreatureType$ True`: every arrow must name a creature sharing a creature
/// type with the others (Secret Tunnel). ChangeZone checks its own copy in the zone handler. A target whose creature
/// types can't be read refuses, never passes.
QString sameCreatureTypeReason(const rules::CardScriptLibrary &library,
                               Server_Player *caster,
                               const rules::ScriptAbility &link,
                               const QList<Target> &targets)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (linkSpec.targetsWithSameCreatureType().trimmed() != QLatin1String("True") || targets.size() < 2) {
        return {};
    }
    QSet<QString> shared;
    bool first = true;
    for (const Target &each : targets) {
        if (!each.card || !each.controller) {
            return QStringLiteral("can't tell the creature types of one of the targets; resolve it by hand");
        }
        const rules::CardFacts facts = factsOf(library, each.card, each.controller == caster);
        if (!facts.typesKnown) {
            return QStringLiteral("can't tell the creature types of %1; resolve it by hand").arg(nameOf(each.card));
        }
        if (facts.changeling) {
            // Every creature type: it shares with any creature, but intersecting with it would never narrow
            // the others, so it must not make two disjointly typed creatures share a type.
            continue;
        }
        QSet<QString> subtypes;
        for (const QString &word : facts.types) {
            if (!rules::isCardTypeWord(word) && rules::subtypeOwner(word) == QLatin1String("Creature")) {
                subtypes.insert(word);
            }
        }
        if (first) {
            shared = subtypes;
            first = false;
        } else {
            shared.intersect(subtypes);
        }
    }
    // `first` is still true only when every target is a changeling: they all share every type.
    if (!first && shared.isEmpty()) {
        return QStringLiteral("this spell's targets must share a creature type; change an arrow");
    }
    return {};
}

/// T5-TARGET-CONSTRAINTS: `TargetsWithEqualToughness$ True`: every arrow must name a creature of one toughness
/// (V.A.T.S.). A target whose toughness can't be read refuses, never passes.
QString equalToughnessReason(const rules::CardScriptLibrary &library,
                             Server_Player *caster,
                             const rules::ScriptAbility &link,
                             const QList<Target> &targets)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (linkSpec.targetsWithEqualToughness().trimmed() != QLatin1String("True") || targets.size() < 2) {
        return {};
    }
    int toughness = 0;
    bool have = false;
    for (const Target &each : targets) {
        if (!each.card || !each.controller) {
            return QStringLiteral("can't tell the toughness of one of the targets; resolve it by hand");
        }
        const rules::CardFacts facts = factsOf(library, each.card, each.controller == caster);
        if (!facts.powerKnown) {
            return QStringLiteral("can't tell the toughness of %1; resolve it by hand").arg(nameOf(each.card));
        }
        if (have && toughness != facts.toughness) {
            return QStringLiteral("this spell's targets must have equal toughness; change an arrow");
        }
        toughness = facts.toughness;
        have = true;
    }
    return {};
}

} // namespace

namespace resolveinternal
{

/// Whether @p link needs a target the player must draw, by a number the card states (@p min as targetRange read it). A
/// computed `TargetMin$` may be worked out wrongly, so a refusal over one stays an automation gap.
bool needsDrawnTarget(const rules::ScriptAbility &link, int min)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    bool plain = false;
    linkSpec.targetMin(QStringLiteral("1")).trimmed().toInt(&plain);
    return plain && min > 0;
}

/// CR 608.2b: every target the spell had has left (its arrows went with it), so nothing is left to act on.
bool allTargetsVanished(const Server_Card *spell, qsizetype arrowCount)
{
    return arrowCount == 0 && spell->getVanishedTargets() > 0;
}

/// CR 608.2b: @p arrowCount arrows short of @p min, but the shortfall is targets that left while the spell waited (each
/// deleted its arrow and was counted in getVanishedTargets), not an arrow the caster forgot to draw. The spell resolves
/// with the targets it still has and each effect on a gone target does nothing. False with no arrow left: that is
/// allTargetsVanished, which fizzles.
bool vanishedCoversShortfall(const Server_Card *spell, int min, qsizetype arrowCount)
{
    return arrowCount > 0 && arrowCount < min && spell->getVanishedTargets() >= min - int(arrowCount);
}

} // namespace resolveinternal

namespace
{

QString namedTargetController(Server_Player *caster,
                              const Server_Card *spell,
                              const Server_Card *source,
                              const rules::ScriptAbility &link,
                              Server_Player *parentTargetController,
                              QList<Server_Player *> &named,
                              bool &active);

} // namespace

namespace resolveinternal
{

/// Whether @p link accepts what the vanished @p target was. A target whose facts were not read, or that the selector
/// can't judge, fits no link: it excuses nothing (refusal stays refusal).
bool vanishedFitsLink(const VanishedTarget &target,
                      const rules::ScriptAbility &link,
                      const QStringList &otherZones,
                      bool allowX)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (!target.known) {
        return false;
    }
    const QString valid = linkSpec.validTgts().trimmed();
    const rules::TargetSpec spec = rules::TargetSpec::parse(valid, allowX, true, allowX, allowX);
    if (target.player) {
        return spec.players != rules::TargetSpec::None;
    }
    const bool battlefieldAllowed = otherZones.isEmpty() || otherZones.contains(QLatin1String(ZoneNames::TABLE));
    const bool onBattlefield = target.zone == QLatin1String(ZoneNames::TABLE);
    if (!spec.hasCards || (onBattlefield ? !battlefieldAllowed : !otherZones.contains(target.zone))) {
        return false;
    }
    return spec.cards.matches(target.facts) == rules::Match::Yes;
}

/// TargetsWithDefinedController$: readLinkTargets refuses a target outside the named players, so a vanished target
/// counts for @p link only if one of them controlled it (none nameable: it doesn't count).
bool vanishedControllerFits(const VanishedTarget &target,
                            Server_Player *caster,
                            const Server_Card *spell,
                            const Server_Card *source,
                            const rules::ScriptAbility &link,
                            Server_Player *parentTargetController)
{
    QList<Server_Player *> named;
    bool constrained = false;
    const bool controllerKnown =
        namedTargetController(caster, spell, source, link, parentTargetController, named, constrained).isEmpty();
    if (!constrained) {
        return true;
    }
    return controllerKnown && !target.player &&
           std::any_of(named.cbegin(), named.cend(), [&target](const Server_Player *each) {
               return each && each->getPlayerId() == target.controllerId;
           });
}

/// Which link each of @p chosen (in the order chosen) belongs to, -1 for one no link has room for.
///
/// The split is made over every target the spell was given, the lost ones included: a lost target keeps its place on
/// its own link, which then does nothing with it, and the other links keep the targets chosen for them (CR 608.2b).
///
/// TGT-ORDER: the caster may draw the arrows in any order, so a target goes to a link that takes it, as many of them as
/// possible (an augmenting-path matching, a link's capacity being its TargetMax$). A greedy split would spend a target
/// chosen for a later link on an earlier one (#2121). #2455: a fitting link with room comes first, in link order, so
/// links that accept the same objects take them in drawn order; an earlier target is re-routed only when no fitting
/// link has room.
///
/// With @p fillMinimums a link holding more than its own minimum then yields a target to a link still short of its own
/// (an optional link ahead of a mandatory one).
QList<int> splitTargets(const QList<ChosenTarget> &chosen, const QList<LinkCount> &counts, bool fillMinimums)
{
    QList<quint64> links;
    for (const ChosenTarget &each : chosen) {
        links.append(each.links);
    }
    const auto fits = [&links](int target, int link) {
        return link < 64 && (links.at(target) & (quint64{1} << link)) != 0;
    };
    QList<QList<int>> held(counts.size()); // link -> targets
    QList<bool> seen;
    const auto place = [&](const auto &self, int target) -> bool {
        for (int r = 0; r < counts.size(); ++r) {
            if (!seen.at(r) && held.at(r).size() < counts.at(r).max && fits(target, r)) {
                held[r].append(target);
                return true;
            }
        }
        for (int r = 0; r < counts.size(); ++r) {
            if (seen.at(r) || !fits(target, r)) {
                continue;
            }
            seen[r] = true;
            for (int k = 0; k < held.at(r).size(); ++k) {
                if (self(self, held.at(r).at(k))) {
                    held[r].removeAt(k);
                    held[r].append(target);
                    return true;
                }
            }
        }
        return false;
    };
    QList<int> homeless;
    for (int t = 0; t < chosen.size(); ++t) {
        seen = QList<bool>(counts.size(), false);
        if (!place(place, t)) {
            homeless.append(t);
        }
    }
    for (const int t : std::as_const(homeless)) {
        links[t] |= chosen.at(t).otherLinks;
        seen = QList<bool>(counts.size(), false);
        place(place, t);
    }
    for (int needy = 0; fillMinimums && needy < counts.size(); ++needy) {
        bool moved = true;
        while (moved && held.at(needy).size() < counts.at(needy).min) {
            moved = false;
            for (int donor = 0; donor < counts.size() && !moved; ++donor) {
                if (donor == needy || held.at(donor).size() <= counts.at(donor).min) {
                    continue;
                }
                for (int k = 0; k < held.at(donor).size() && !moved; ++k) {
                    if (fits(held.at(donor).at(k), needy)) {
                        held[needy].append(held[donor].takeAt(k));
                        moved = true;
                    }
                }
            }
        }
    }
    QList<int> linkOf(chosen.size(), -1);
    for (int r = 0; r < held.size(); ++r) {
        for (const int target : held.at(r)) {
            linkOf[target] = r;
        }
    }
    return linkOf;
}

/// More of @p chosen (in the order chosen) than the links take: the later ones were drawn for targets that left. Each
/// takes the place of the lost target it replaces, and what is left over of the lost ones is dropped.
///
/// An arrow doesn't say which target it replaces. When as many were drawn as targets they fit were lost, they replace
/// them in order, as far as each fits. Otherwise every new target must have one link it can go to, or this returns
/// false, as the place decides which effect the new target gets.
bool placeRedrawnTargets(QList<ChosenTarget> &chosen, const QList<LinkCount> &counts)
{
    int room = 0;
    for (const LinkCount &each : counts) {
        room += each.max;
    }
    if (chosen.size() <= room) {
        return true;
    }
    QList<ChosenTarget> placed = chosen.mid(0, room);
    const QList<ChosenTarget> later = chosen.mid(room);
    const QList<int> linkOf = splitTargets(placed, counts, true);
    QList<int> places; // the lost targets a later one could replace
    for (int p = 0; p < placed.size(); ++p) {
        if (placed.at(p).vanished >= 0 && std::any_of(later.cbegin(), later.cend(), [&](const ChosenTarget &each) {
                return (each.links & placed.at(p).links) != 0;
            })) {
            places.append(p);
        }
    }
    // A later target that left as well may have been drawn again too, so the count says nothing if one follows it.
    bool inOrder = later.size() == places.size();
    bool leftBefore = false;
    for (const ChosenTarget &each : later) {
        inOrder = inOrder && !(leftBefore && each.arrow >= 0);
        leftBefore = leftBefore || each.vanished >= 0;
    }
    QList<ChosenTarget> redrawn;
    QList<ChosenTarget> fits; // the same targets, their links being the places they fit
    for (const ChosenTarget &each : later) {
        if (!inOrder && each.vanished >= 0) {
            continue;
        }
        ChosenTarget fit;
        for (int q = 0; q < places.size() && q < 64; ++q) {
            if ((each.links & placed.at(places.at(q)).links) != 0) {
                fit.links |= quint64{1} << q;
            }
        }
        redrawn.append(each);
        fits.append(fit);
    }
    const QList<LinkCount> spots(places.size(), LinkCount{0, 1});
    const QList<int> spotOf = splitTargets(fits, spots, false);
    for (int r = 0; !inOrder && r < fits.size(); ++r) {
        int onlyLink = -1;
        for (int q = 0; q < places.size() && q < 64; ++q) {
            if ((fits.at(r).links & (quint64{1} << q)) == 0) {
                continue;
            }
            QList<ChosenTarget> other = fits;
            other[r].links = quint64{1} << q;
            const QList<int> otherSpotOf = splitTargets(other, spots, false);
            if (otherSpotOf.at(r) < 0 || otherSpotOf.count(-1) > spotOf.count(-1)) {
                continue; // it would leave another new target without a place
            }
            const int place = places.at(q);
            const int link = linkOf.at(place) >= 0 ? linkOf.at(place) : int(counts.size()) + place;
            if (onlyLink >= 0 && link != onlyLink) {
                return false;
            }
            onlyLink = link;
        }
    }
    QList<ChosenTarget> unplaced;
    for (int r = 0; r < redrawn.size(); ++r) {
        if (spotOf.at(r) >= 0) {
            placed[places.at(spotOf.at(r))] = redrawn.at(r);
        } else if (redrawn.at(r).arrow >= 0) {
            unplaced.append(redrawn.at(r));
        }
    }
    chosen = placed + unplaced;
    while (chosen.size() > room) {
        const auto left =
            std::find_if(chosen.begin(), chosen.end(), [](const ChosenTarget &each) { return each.vanished >= 0; });
        if (left == chosen.end()) {
            break; // too many arrows
        }
        chosen.erase(left);
    }
    return true;
}

/// The refusal for @p count arrows on a link that takes @p min..@p max, or an empty string.
QString arrowCountReason(const Server_Card *spell, const rules::ScriptAbility &link, int min, int max, int count)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    if (count == 0 && max == 0) {
        return {}; // an amount worked out to no targets: nothing to point at
    }
    if (count == 0) {
        if (min == 0) {
            return {}; // TargetMin$ 0 with nothing chosen: it resolves with no targets (CR 601.2c, 608.2b)
        }
        QString reason = QStringLiteral("draw an arrow from this spell on the stack to its target, then resolve");
        if (linkSpec.targetMin().trimmed() == QLatin1String("0")) {
            reason += QStringLiteral(" (or put it in the graveyard by hand if it has no target)");
        }
        return reason;
    }
    if (max == 1 && count > 1) {
        return QStringLiteral("this spell has one target; remove the extra arrows");
    }
    if (count > max || (count < min && !vanishedCoversShortfall(spell, min, count))) {
        return min == max ? QStringLiteral("this spell needs %1 targets, but has %2 arrows; draw or remove arrows")
                                .arg(min)
                                .arg(count)
                          : QStringLiteral("this spell needs %1 to %2 targets, but has %3 arrows; draw or remove "
                                           "arrows")
                                .arg(min)
                                .arg(max)
                                .arg(count);
    }
    return {};
}

} // namespace resolveinternal

namespace
{

/// TargetsWithDefinedController$ on a targeted effect other than ChangeZone (which checks its own, in the zone
/// handler): the players the link names, read from the offered trigger's record. @p active is false when the link has
/// no such key. An empty @p named with @p active set means the player could not be told, which refuses every target.
/// @p parentTargetController is the controller of the latest targeted link's one target, for
/// `ParentTargetedController`; null when that link took none or several.
QString namedTargetController(Server_Player *caster,
                              const Server_Card *spell,
                              const Server_Card *source,
                              const rules::ScriptAbility &link,
                              Server_Player *parentTargetController,
                              QList<Server_Player *> &named,
                              bool &active)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    active = linkSpec.hasTargetsWithDefinedController() && link.api != QLatin1String("ChangeZone");
    if (!active) {
        return {};
    }
    Server_Game *game = caster ? caster->getGame() : nullptr;
    if (!game) {
        return QStringLiteral("can't tell which player the targets must be controlled by; resolve it by hand");
    }
    EffectPlanContext context;
    context.game = game;
    context.caster = caster;
    context.spell = const_cast<Server_Card *>(spell);
    context.sourcePermanent = const_cast<Server_Card *>(source);
    context.parentTargetController = parentTargetController;
    context.players = livePlayers(game);
    const QString reason = definedresolver::resolvePlayers(
        rules::PlayerSpec::parse(linkSpec.targetsWithDefinedController().trimmed()), context, named);
    if (!reason.isEmpty()) {
        return reason;
    }
    if (named.isEmpty()) {
        return QStringLiteral("can't tell which player the targets must be controlled by; resolve it by hand");
    }
    return {};
}

} // namespace

namespace resolveinternal
{

/// TargetsWithSameController$ / TargetsWithDifferentControllers$ / TargetsForEachPlayer$: read from whose zone each
/// card is in (one target per player is the same check as different controllers). Shared by every path that fixes a
/// link's targets (arrows, the controller's pick from a prompt, a random pick), so none can take a set the card
/// forbids. Empty when the set is fine.
QString controllerSetReason(const rules::ScriptAbility &link, const QList<Target> &targets)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const bool same = linkSpec.targetsWithSameController().trimmed() == QLatin1String("True");
    const bool different = linkSpec.targetsWithDifferentControllers().trimmed() == QLatin1String("True") ||
                           linkSpec.targetsForEachPlayer().trimmed() == QLatin1String("True");
    if ((same || different) && targets.size() > 1) {
        QSet<const Server_Player *> controllers;
        for (const Target &each : targets) {
            const Server_Player *who = each.card ? each.controller : each.player;
            if (!who) {
                return QStringLiteral("can't tell who controls one of the targets; resolve it by hand");
            }
            if (different && controllers.contains(who)) {
                return QStringLiteral("this spell's targets must have different controllers; change an arrow");
            }
            controllers.insert(who);
        }
        if (same && controllers.size() > 1) {
            return QStringLiteral("this spell's targets must share one controller; change an arrow");
        }
    }
    return {};
}

/// Reads what each of @p arrows points at, for @p link. When @p dropIllegal is true (a spell with several arrows),
/// an arrow whose target is definitely illegal is dropped (TGT-LINKS: the spell still acts on the legal ones; a spell
/// with none left fizzles) and its reason goes to @p dropped. Targets whose legality is Unknown, single-arrow illegal
/// targets, or declarations that can't be read at all (duplicate targets, controller constraints) return a refusal.
QString readLinkTargets(const rules::CardScriptLibrary &library,
                        Server_Player *caster,
                        const Server_Card *spell,
                        const Server_Card *source,
                        const rules::ScriptAbility &link,
                        const QList<Server_Arrow *> &arrows,
                        QList<Target> &targets,
                        QStringList &dropped,
                        const QStringList &otherZones,
                        bool dropIllegal,
                        bool allowX,
                        std::optional<int> xValue,
                        Server_Player *parentTargetController,
                        QList<const Server_Arrow *> *keptArrows)
{
    QList<Target> seenTargets;
    for (const Server_Arrow *arrow : arrows) {
        Target target;
        QString reason;
        const Legality legality = readTarget(library, caster, spell, source, link, arrow, target, otherZones, reason,
                                             allowX, xValue, parentTargetController);
        if (legality == Legality::Unknown) {
            return reason;
        }
        if (legality == Legality::Illegal) {
            // FIZZLE-SINGLE-TARGET (608.2b): an arrow that was legal when drawn and is illegal now (hexproof, left the
            // zone, changed controller...) is dropped like any other illegal target; a spell left with none fizzles.
            if (!dropIllegal && arrow->getDrawnLegality() != Server_Arrow::DrawnLegality::Legal) {
                return reason;
            }
            dropped.append(reason);
            continue;
        }
        for (const Target &seen : seenTargets) {
            if ((target.card && seen.card == target.card) || (target.player && seen.player == target.player)) {
                return QStringLiteral("this spell has two arrows to the same target; remove one");
            }
        }
        seenTargets.append(target);
        targets.append(target);
        if (keptArrows) {
            keptArrows->append(arrow);
        }
    }
    // TargetsWithDefinedController$: every target is a card controlled by the player the link names.
    QList<Server_Player *> named;
    bool constrained = false;
    if (const QString reason =
            namedTargetController(caster, spell, source, link, parentTargetController, named, constrained);
        !reason.isEmpty()) {
        return reason;
    }
    if (constrained) {
        for (const Target &each : targets) {
            if (!each.card || !each.controller || !named.contains(each.controller)) {
                return QStringLiteral("every target must be controlled by the player the spell names; change an arrow");
            }
        }
    }
    if (const QString reason = controllerSetReason(link, targets); !reason.isEmpty()) {
        return reason;
    }
    // TargetsWithoutSameCreatureType$ True: the arrows name creatures of pairwise different creature types.
    if (const QString reason = sharedCreatureTypeReason(library, caster, link, targets); !reason.isEmpty()) {
        return reason;
    }
    // TargetsWithSameCreatureType$ True: the arrows name creatures sharing a creature type. ChangeZone checks its
    // own copy in the zone handler.
    if (link.api != QLatin1String("ChangeZone")) {
        if (const QString reason = sameCreatureTypeReason(library, caster, link, targets); !reason.isEmpty()) {
            return reason;
        }
    }
    // TargetsWithEqualToughness$ True: the arrows name creatures of one toughness.
    if (const QString reason = equalToughnessReason(library, caster, link, targets); !reason.isEmpty()) {
        return reason;
    }
    return {};
}

/// OFFER-TARGET: every target @p link could take, for an offered trigger with no arrow: the players and the cards on
/// the battlefield (and in the zones the handler names) that pass the same checks an arrow's target does. A target
/// whose legality can't be told sets @p unknownSeen and is left out.
void collectLegalTargets(const rules::CardScriptLibrary &library,
                         Server_Player *caster,
                         const Server_Card *spell,
                         const Server_Card *source,
                         const rules::ScriptAbility &link,
                         const QStringList &otherZones,
                         const QList<Server_Player *> &players,
                         bool allowX,
                         std::optional<int> xValue,
                         QList<Target> &out,
                         bool &unknownSeen,
                         Server_Player *parentTargetController)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const QString valid = linkSpec.validTgts().trimmed();
    const rules::TargetSpec spec = rules::TargetSpec::parse(valid, allowX, true, allowX, allowX);
    if (!spec.isSupported()) {
        unknownSeen = true;
        return;
    }
    QString ignored;
    QList<Server_Player *> named;
    bool constrained = false;
    if (!namedTargetController(caster, spell, source, link, parentTargetController, named, constrained).isEmpty()) {
        unknownSeen = true; // the named player can't be told: offer nothing, and the caller refuses
        return;
    }
    for (Server_Player *player : players) {
        if (spec.players != rules::TargetSpec::None && !constrained) {
            const Legality legality = playerTargetLegality(spec, valid, caster, player, ignored, &library, spell);
            if (legality == Legality::Legal &&
                afterStackTargetLegality(library, link, nullptr, caster, player, spell, ignored) == Legality::Legal) {
                Target target;
                target.player = player;
                out.append(target);
            }
        }
        if (!spec.hasCards) {
            continue;
        }
        QStringList zoneNames;
        if (otherZones.isEmpty() || otherZones.contains(QLatin1String(ZoneNames::TABLE))) {
            zoneNames.append(QString::fromLatin1(ZoneNames::TABLE));
        }
        for (const QString &other : otherZones) {
            if (other != QLatin1String(ZoneNames::TABLE)) {
                zoneNames.append(other);
            }
        }
        for (const QString &zoneName : zoneNames) {
            Server_CardZone *zone = player->getZones().value(zoneName);
            for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                Server_Player *controller = nullptr;
                const Legality legality =
                    zoneName == QLatin1String(ZoneNames::STACK) && picksStackObjectWithTargets(link)
                        ? stackObjectWithTargetsLegality(library, caster, spec, valid, card, spell, source, otherZones,
                                                         controller, ignored, xValue)
                        : cardTargetLegality(library, caster, spec, valid, card, controller, ignored, source,
                                             otherZones, spell, xValue, link.api == QLatin1String("CopySpellAbility"),
                                             parentTargetController);
                if (legality == Legality::Unknown) {
                    unknownSeen = true;
                } else if (legality == Legality::Legal && (!constrained || named.contains(controller)) &&
                           controllerPropertyReason(library, link, caster, card, controller).isEmpty()) {
                    Target target;
                    target.card = card;
                    target.controller = controller;
                    target.zone = zoneName;
                    out.append(target);
                }
            }
        }
    }
}

/// MUST-TARGET: the refusal when @p chosen (every target the spell's @p links took, together) include none of what a
/// `Mode$ MustTarget` static demands although a legal target of that kind exists on the battlefield (601.2c: the
/// requirement is on the whole set of targets, not on each link). Counter links and links aimed at other zones can't
/// offer a battlefield permanent and are left out.
QString mustTargetRefusal(const rules::CardScriptLibrary &library,
                          Server_Player *caster,
                          const Server_Card *spell,
                          const Server_Card *source,
                          const QList<MustTargetLink> &links,
                          const QList<Target> &chosen,
                          bool allowX,
                          std::optional<int> xValue)
{
    Server_Game *game = caster ? caster->getGame() : nullptr;
    // An empty @p chosen is judged too: an "up to N" link (`TargetMin$ 0`) that took nothing must still have taken a
    // legal Flagbearer (601.2c).
    for (const serverrules::MustTargetRule &rule : serverrules::mustTargetRules(game, library, caster, spell)) {
        bool satisfied = false;
        for (const Target &target : chosen) {
            satisfied = satisfied || (target.card && serverrules::mustTargetMatches(library, rule, target.card));
        }
        if (satisfied) {
            continue;
        }
        for (const MustTargetLink &each : links) {
            if (!each.link || each.max <= 0 || each.link->api == QLatin1String("Counter") ||
                !rules::ResolveTargetsLinkSpec(*each.link).hasValidTgts() ||
                (!each.otherZones.isEmpty() && !each.otherZones.contains(QLatin1String(ZoneNames::TABLE)))) {
                continue;
            }
            QList<Target> legal;
            bool unknownSeen = false;
            collectLegalTargets(library, caster, spell, source, *each.link, each.otherZones, livePlayers(game), allowX,
                                xValue, legal, unknownSeen);
            for (const Target &candidate : legal) {
                if (candidate.card && serverrules::mustTargetMatches(library, rule, candidate.card)) {
                    return QStringLiteral("%1 requires you to choose %2 as a target if able")
                        .arg(nameOf(rule.host), nameOf(candidate.card));
                }
            }
        }
    }
    return {};
}

/// T8-RADIANCE: `Radiance$ True` spreads a link's chosen card targets to every other permanent of the ValidTgts$ type
/// that shares a colour with one of them. The spread permanents are not targeted (hexproof and protection don't stop
/// them), so only the selector and the colours are read. Returns a refusal when a colour or a match can't be told.
QString spreadRadiance(const rules::CardScriptLibrary &library,
                       Server_Player *caster,
                       const Server_Card *source,
                       const rules::ScriptAbility &link,
                       const QList<Server_Player *> &players,
                       QList<Target> &targets)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const QString valid = linkSpec.validTgts().trimmed();
    const rules::TargetSpec spec = rules::TargetSpec::parse(valid, true, true, true, true);
    if (!spec.isSupported() || !spec.hasCards) {
        return QStringLiteral("can't tell which permanents Radiance reaches (%1); resolve it by hand").arg(valid);
    }
    QStringList seeds; // the colours of the chosen targets
    for (const Target &each : targets) {
        if (!each.card) {
            continue;
        }
        const rules::CardFacts facts =
            factsOf(library, each.card, each.controller == caster, false, false, source, false);
        if (!facts.colorsKnown) {
            return QStringLiteral("can't tell the colours of %1; resolve it by hand").arg(nameOf(each.card));
        }
        seeds.append(facts.colors);
    }
    QList<Target> added;
    for (Server_Player *player : players) {
        Server_CardZone *zone = player->getZones().value(QString::fromLatin1(ZoneNames::TABLE));
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            const bool taken =
                std::any_of(targets.cbegin(), targets.cend(), [card](const Target &each) { return each.card == card; });
            if (taken || !serverrules::exists(card)) {
                continue;
            }
            const rules::CardFacts facts = factsOf(library, card, player == caster, source && card == source, false,
                                                   source, !spec.cards.keywordsRead().isEmpty());
            const rules::Match m = spec.cards.matches(facts);
            if (m == rules::Match::No) {
                continue;
            }
            if (m == rules::Match::Unknown || !facts.colorsKnown) {
                return QStringLiteral("can't tell whether %1 shares a colour with the target; resolve it by hand")
                    .arg(nameOf(card));
            }
            const bool shares = std::any_of(facts.colors.cbegin(), facts.colors.cend(),
                                            [&seeds](const QString &color) { return seeds.contains(color); });
            if (shares) {
                Target target;
                target.card = card;
                target.controller = player;
                target.zone = QString::fromLatin1(ZoneNames::TABLE);
                added.append(target);
            }
        }
    }
    targets.append(added);
    return {};
}

/// What is left to do by hand when the link at @p at of @p chain is skipped: its own text, else its name and the text
/// of the link before it, uncut (a script often writes the whole effect on the first link, what is left at its end).
QString describeSkippedLink(const QList<rules::ScriptAbility> &chain,
                            qsizetype at,
                            const QStringList &reasons,
                            const QString &cardName)
{
    const rules::ScriptAbility &link = chain.at(at);
    const auto named = [&cardName](QString text) {
        text.replace(QLatin1String("CARDNAME"), cardName);
        text.replace(QLatin1String("NICKNAME"), cardName);
        return text;
    };
    QString text = rules::ResolveTargetsLinkSpec(link).spellDescription().trimmed();
    if (text.isEmpty()) {
        text = rules::ResolveTargetsLinkSpec(link).stackDescription().trimmed();
    }
    if (!text.isEmpty()) {
        text = named(text);
        if (text.size() > 160) {
            text = text.left(157) + QStringLiteral("...");
        }
        return text;
    }
    const QString api = link.api.isEmpty() ? QStringLiteral("effect") : link.api;
    for (qsizetype before = at - 1; before >= 0; --before) {
        const QString whole = rules::ResolveTargetsLinkSpec(chain.at(before)).spellDescription().trimmed();
        if (!whole.isEmpty()) {
            return QStringLiteral("%1, the rest of \"%2\"").arg(api, named(whole));
        }
    }
    if (reasons.isEmpty() || (reasons.size() == 1 && reasons.first() == QStringLiteral("api:") + api)) {
        return api;
    }
    return QStringLiteral("%1 (%2)").arg(api, reasons.join(QStringLiteral(", ")));
}

} // namespace resolveinternal

static void collectTargetedLinksFromStep(const rules::CardFace &face,
                                         const rules::ScriptAbility &start,
                                         const Server_Card *spell,
                                         QList<rules::ScriptAbility> &links,
                                         int depth)
{
    if (depth > 8) {
        return;
    }
    int length = 0;
    for (rules::ScriptAbility step = start; step.isValid() && length < 16; ++length) {
        if (step.api == QLatin1String("Charm") && spell && spell->getCastModesChosen() && !spell->isOfferedAbility() &&
            !spell->isOfferedTrigger()) {
            const QStringList modes = rules::ResolveTargetsLinkSpec(step).choices().split(',', Qt::SkipEmptyParts);
            const bool canRepeat = rules::ResolveTargetsLinkSpec(step).canRepeatModes().trimmed().compare(
                                       QLatin1String("True"), Qt::CaseInsensitive) == 0;
            QStringList chosen;
            if (canRepeat) {
                for (const QString &mode : spell->getCastModes()) {
                    if (modes.contains(mode) && face.svars.contains(mode)) {
                        chosen.append(mode);
                    }
                }
            } else {
                for (const QString &mode : modes) {
                    const QString trimmed = mode.trimmed();
                    if (spell->getCastModes().contains(trimmed) && face.svars.contains(trimmed)) {
                        chosen.append(trimmed);
                    }
                }
            }
            for (const QString &key : chosen) {
                const rules::ScriptAbility parsed = rules::ScriptAbility::parse(face.svars.value(key));
                collectTargetedLinksFromStep(face,
                                             step.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed,
                                             spell, links, depth + 1);
            }
        } else if (rules::ResolveTargetsLinkSpec(step).hasValidTgts()) {
            links.append(step);
        }
        const QString sub = rules::ResolveTargetsLinkSpec(step).subAbility();
        if (sub.isEmpty()) {
            break;
        }
        step = rules::ScriptAbility::parse(face.svars.value(sub));
    }
}

static bool targetedLinksInChain(const rules::CardFace &face,
                                 const rules::ScriptAbility &start,
                                 const Server_Card *spell,
                                 QList<rules::ScriptAbility> &links,
                                 Response_ValidTargets::Status &status,
                                 QString &reason)
{
    links.clear();
    collectTargetedLinksFromStep(face, start, spell, links, 0);
    if (links.isEmpty()) {
        status = Response_ValidTargets::NO_TARGETS;
        reason = QStringLiteral("this spell has no target");
        return false;
    }
    return true;
}

/// The targeted links of @p face's spell ability chain, in order, for the valid-target query.
/// Returns false with @p status and @p reason set when there are none or it can't be told.
static bool targetedLinks(const rules::CardFace &face,
                          const Server_Card *spell,
                          QList<rules::ScriptAbility> &links,
                          Response_ValidTargets::Status &status,
                          QString &reason)
{
    bool multipleSpells = false;
    const bool hasCleaveLine = rules::spellAbilityIndexForCast(face, true) >= 0;
    const bool cleaveCast = spell && hasCleaveLine && (spell->isCleaveCast() || spell->getAltCostPaid() < 0);
    const int spellIdx = rules::spellAbilityIndexForCast(face, cleaveCast, &multipleSpells);
    if (multipleSpells) {
        status = Response_ValidTargets::UNSUPPORTED;
        reason = QStringLiteral("this spell has several modes");
        return false;
    }
    status = Response_ValidTargets::NO_TARGETS;
    if (spellIdx == -1) {
        // An Aura spell targets what its `K:Enchant:` keyword says (303.4a).
        rules::ScriptAbility auraLink;
        if (effecthandlers::auraSpellLink(face, auraLink)) {
            links = {auraLink};
            return true;
        }
        reason = QStringLiteral("not a spell with an effect");
        return false;
    }
    return targetedLinksInChain(face, face.abilities[spellIdx], spell, links, status, reason);
}

static void
copyResponseToSlot(const Response_ValidTargets &src, bool targetUnique, Response_ValidTargets::TargetSlot &dst)
{
    dst.mutable_legal_cards()->CopyFrom(src.legal_cards());
    dst.mutable_unknown_cards()->CopyFrom(src.unknown_cards());
    dst.mutable_legal_player_ids()->CopyFrom(src.legal_player_ids());
    dst.set_min_targets(src.min_targets());
    dst.set_max_targets(src.max_targets());
    if (src.has_prompt_text()) {
        dst.set_prompt_text(src.prompt_text());
    }
    dst.mutable_target_zones()->CopyFrom(src.target_zones());
    dst.set_allow_duplicate_targets(src.allow_duplicate_targets());
    dst.set_target_unique(targetUnique);
}

static void copySlotToTopLevel(const Response_ValidTargets::TargetSlot &src, Response_ValidTargets &dst)
{
    dst.set_status(Response_ValidTargets::OK);
    dst.mutable_legal_cards()->CopyFrom(src.legal_cards());
    dst.mutable_unknown_cards()->CopyFrom(src.unknown_cards());
    dst.mutable_legal_player_ids()->CopyFrom(src.legal_player_ids());
    dst.set_min_targets(src.min_targets());
    dst.set_max_targets(src.max_targets());
    if (src.has_prompt_text()) {
        dst.set_prompt_text(src.prompt_text());
    }
    dst.mutable_target_zones()->CopyFrom(src.target_zones());
    dst.set_allow_duplicate_targets(src.allow_duplicate_targets());
}

static QString formatManaShards(const rules::ManaCost &mana)
{
    QString out;
    for (const rules::ManaShard &shard : mana.shards) {
        const QString text = shard.text.trimmed();
        if (text.isEmpty()) {
            continue;
        }
        if (text.startsWith(QLatin1Char('{')) && text.endsWith(QLatin1Char('}'))) {
            out.append(text);
        } else {
            out.append(QStringLiteral("{%1}").arg(text));
        }
    }
    return out;
}

static QString formatWardCost(const QString &rawCost)
{
    const QString trimmed = rawCost.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const rules::UnlessSpec wardSpec =
        rules::UnlessSpec::parse(rules::LinkBuilder::db("GainLife").param("UnlessCost", trimmed).build());
    if (!wardSpec.isSupported()) {
        return trimmed;
    }
    if (wardSpec.manaOnly()) {
        const QString mana = formatManaShards(wardSpec.cost.mana);
        return mana.isEmpty() ? trimmed : mana;
    }
    QString text = wardSpec.partText();
    if (wardSpec.allParts().size() == 1 && wardSpec.part.kind == QLatin1String("PayLife")) {
        text = QStringLiteral("pay %1").arg(text);
    }
    if (wardSpec.hasMana && !wardSpec.cost.mana.isEmpty()) {
        const QString mana = formatManaShards(wardSpec.cost.mana);
        if (!mana.isEmpty()) {
            return text.isEmpty() ? mana : QStringLiteral("%1, %2").arg(mana, text);
        }
    }
    if (!text.isEmpty()) {
        text[0] = text[0].toUpper();
    }
    return text.isEmpty() ? trimmed : text;
}

static QString joinOrList(const QStringList &items)
{
    if (items.isEmpty()) {
        return {};
    }
    if (items.size() == 1) {
        return items[0];
    }
    if (items.size() == 2) {
        return QStringLiteral("%1 or %2").arg(items[0], items[1]);
    }
    QStringList head = items;
    const QString last = head.takeLast();
    return QStringLiteral("%1, or %2").arg(head.join(QStringLiteral(", ")), last);
}

static QString pluralizeWord(const QString &word)
{
    if (word == QLatin1String("ability")) {
        return QStringLiteral("abilities");
    }
    if (word.endsWith(QLatin1Char('s')) || word.endsWith(QLatin1Char('x'))) {
        return word;
    }
    return word + QLatin1Char('s');
}

static QString formatCardTerm(const QString &rawTerm, bool plural)
{
    const QStringList parts = rawTerm.trimmed().split(QLatin1Char('.'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return {};
    }
    QString base = parts[0].toLower();
    if (base == QLatin1String("spell")) {
        base = QStringLiteral("spell");
    }
    if (plural) {
        base = pluralizeWord(base);
    }
    QStringList prefixes;
    QStringList suffixes;
    for (int i = 1; i < parts.size(); ++i) {
        const QString mod = parts[i];
        if (mod == QLatin1String("Other")) {
            prefixes.prepend(plural ? QStringLiteral("other") : QStringLiteral("another"));
        } else if (mod == QLatin1String("YouCtrl") || mod == QLatin1String("Ctrl")) {
            suffixes.append(QStringLiteral("you control"));
        } else if (mod == QLatin1String("OppCtrl") || mod == QLatin1String("YouDontCtrl")) {
            suffixes.append(QStringLiteral("an opponent controls"));
        } else if (mod == QLatin1String("Tapped")) {
            prefixes.append(QStringLiteral("tapped"));
        } else if (mod == QLatin1String("Untapped")) {
            prefixes.append(QStringLiteral("untapped"));
        } else if (mod == QLatin1String("Attacking")) {
            prefixes.append(QStringLiteral("attacking"));
        } else if (mod == QLatin1String("Blocking")) {
            prefixes.append(QStringLiteral("blocking"));
        } else if (mod == QLatin1String("Token")) {
            prefixes.append(QStringLiteral("token"));
        } else if (mod == QLatin1String("Legendary")) {
            prefixes.append(QStringLiteral("legendary"));
        } else if (mod.startsWith(QLatin1String("non")) && mod.size() > 3 && mod[3].isUpper()) {
            prefixes.append(QStringLiteral("non%1").arg(mod.mid(3).toLower()));
        }
    }
    QString phrase = base;
    if (!prefixes.isEmpty()) {
        phrase = QStringLiteral("%1 %2").arg(prefixes.join(QLatin1Char(' ')), phrase);
    }
    if (!suffixes.isEmpty()) {
        phrase = QStringLiteral("%1 %2").arg(phrase, suffixes.join(QLatin1Char(' ')));
    }
    return phrase;
}

static QString synthesizeTargetPrompt(const rules::ScriptAbility &link,
                                      const rules::TargetSpec *spec,
                                      const rules::CounterKinds *counterKinds,
                                      int minTargets,
                                      int maxTargets,
                                      const QStringList &targetZones)
{
    const rules::ResolveTargetsLinkSpec linkSpec{link};
    const QString explicitPrompt = linkSpec.tgtPrompt().trimmed();
    if (!explicitPrompt.isEmpty()) {
        return explicitPrompt;
    }
    const bool plural = maxTargets > 1;
    QString prefix;
    if (minTargets == 0 && maxTargets == 1) {
        prefix = QStringLiteral("Select up to 1 target ");
    } else if (minTargets == 0 && maxTargets > 1) {
        prefix = QStringLiteral("Select up to %1 target ").arg(maxTargets);
    } else if (minTargets == maxTargets && maxTargets > 1) {
        prefix = QStringLiteral("Select %1 target ").arg(maxTargets);
    } else if (minTargets > 0 && maxTargets > minTargets) {
        prefix = QStringLiteral("Select %1 to %2 target ").arg(minTargets).arg(maxTargets);
    } else {
        prefix = QStringLiteral("Select target ");
    }
    if (counterKinds) {
        QStringList kinds;
        if (counterKinds->spell) {
            kinds.append(plural ? QStringLiteral("spells") : QStringLiteral("spell"));
        }
        if (counterKinds->activated) {
            kinds.append(plural ? QStringLiteral("activated abilities") : QStringLiteral("activated ability"));
        }
        if (counterKinds->triggered) {
            kinds.append(plural ? QStringLiteral("triggered abilities") : QStringLiteral("triggered ability"));
        }
        if (kinds.isEmpty()) {
            kinds.append(plural ? QStringLiteral("spells") : QStringLiteral("spell"));
        }
        return prefix + joinOrList(kinds);
    }
    if (!spec) {
        return QStringLiteral("Select target");
    }
    if (spec->cardTerms.contains(QStringLiteral("Any")) && spec->players == rules::TargetSpec::Any) {
        if (minTargets == 1 && maxTargets == 1) {
            return QStringLiteral("Select any target");
        }
        if (minTargets == 0 && maxTargets == 1) {
            return QStringLiteral("Select up to 1 target");
        }
        if (minTargets == 0 && maxTargets > 1) {
            return QStringLiteral("Select up to %1 targets").arg(maxTargets);
        }
        if (minTargets == maxTargets && maxTargets > 1) {
            return QStringLiteral("Select %1 targets").arg(maxTargets);
        }
        return QStringLiteral("Select %1 to %2 targets").arg(minTargets).arg(maxTargets);
    }
    QStringList subjects;
    if (spec->hasCards) {
        for (const QString &term : spec->cardTerms) {
            if (term == QLatin1String("Any")) {
                for (const QString &anyTerm :
                     {QStringLiteral("creature"), QStringLiteral("planeswalker"), QStringLiteral("battle")}) {
                    const QString formatted = plural ? pluralizeWord(anyTerm) : anyTerm;
                    if (!subjects.contains(formatted)) {
                        subjects.append(formatted);
                    }
                }
                continue;
            }
            const QString formatted = formatCardTerm(term, plural);
            if (!formatted.isEmpty() && !subjects.contains(formatted)) {
                subjects.append(formatted);
            }
        }
        if (subjects.isEmpty()) {
            const bool offTable = !targetZones.isEmpty() && !targetZones.contains(QLatin1String(ZoneNames::TABLE));
            subjects.append(offTable ? (plural ? QStringLiteral("cards") : QStringLiteral("card"))
                                     : (plural ? QStringLiteral("permanents") : QStringLiteral("permanent")));
        }
    }
    if (spec->players != rules::TargetSpec::None) {
        if (spec->players == rules::TargetSpec::OpponentsOnly) {
            subjects.append(plural ? QStringLiteral("opponents") : QStringLiteral("opponent"));
        } else {
            subjects.append(plural ? QStringLiteral("players") : QStringLiteral("player"));
        }
    }
    const QString subject =
        subjects.isEmpty() ? (plural ? QStringLiteral("targets") : QStringLiteral("target")) : joinOrList(subjects);
    QString zoneSuffix;
    if (!targetZones.isEmpty() && !targetZones.contains(QLatin1String(ZoneNames::TABLE))) {
        QStringList zonePhrases;
        for (const QString &zoneName : targetZones) {
            if (zoneName == QLatin1String(ZoneNames::GRAVE)) {
                zonePhrases.append(QStringLiteral("in a graveyard"));
            } else if (zoneName == QLatin1String(ZoneNames::EXILE)) {
                zonePhrases.append(QStringLiteral("in exile"));
            } else if (zoneName == QLatin1String(ZoneNames::STACK)) {
                zonePhrases.append(QStringLiteral("on the stack"));
            }
        }
        if (!zonePhrases.isEmpty()) {
            zoneSuffix = QLatin1Char(' ') + joinOrList(zonePhrases);
        }
    }
    return prefix + subject + zoneSuffix;
}

static void populateValidTargetsMetadata(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Player *caster,
                                         const rules::ScriptAbility &link,
                                         const rules::TargetSpec *spec,
                                         const rules::CounterKinds *counterKinds,
                                         int minTargets,
                                         int maxTargets,
                                         const QStringList &fallbackZones,
                                         Response_ValidTargets &out)
{
    if (out.status() != Response_ValidTargets::OK) {
        return;
    }
    if (out.target_zones_size() == 0) {
        QStringList seen;
        for (const QString &zoneName : fallbackZones) {
            if (!zoneName.isEmpty() && !seen.contains(zoneName)) {
                seen.append(zoneName);
                out.add_target_zones(zoneName.toStdString());
            }
        }
    }
    QStringList finalZones;
    for (const std::string &zone : out.target_zones()) {
        finalZones.append(QString::fromStdString(zone));
    }
    out.set_prompt_text(
        synthesizeTargetPrompt(link, spec, counterKinds, minTargets, maxTargets, finalZones).toStdString());
    out.set_allow_duplicate_targets(false);
    for (Response_ValidTargets::CardRef &ref : *out.mutable_legal_cards()) {
        if (!ref.zone().empty() && ref.zone() != ZoneNames::TABLE) {
            continue;
        }
        Server_Player *owner = findLivePlayer(game, ref.player_id());
        if (!owner || owner == caster) {
            continue; // Ward triggers only for opponents (CR 702.21a)
        }
        Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
        const Server_Card *card = table ? table->getCard(ref.card_id()) : nullptr;
        if (!card) {
            continue;
        }
        for (const QString &keyword : combatKeywordsOf(library, card)) {
            QString rawCost;
            if (rules::wardCostOf(keyword, rawCost)) {
                ref.add_ward_costs(formatWardCost(rawCost).toStdString());
            }
        }
    }
}

void CardEffectResolver::validTargets(const Server_Card *spell, Response_ValidTargets &out) const
{
    serverrules::BoardEvalScope evalScope(game, library);
    // Q1b: the offered trigger's objects, so a `ValidTgts$ Creature.!TriggeredTarget` style filter can name them
    // while the client picks targets (the same scope the resolve opens).
    std::optional<serverrules::TriggeredObjectsScope> triggeredObjects;
    if (spell->isOfferedTrigger()) {
        const TriggerEventRecord &event = spell->getOfferedEvent();
        // See resolve(): a target card counts as known too, not only a damaged player; Q7a adds the trigger's count
        // value and ChangesZoneAll batch.
        const QList<Server_Card *> batch = event.batchPtrs();
        std::optional<int> xValue = event.amount >= 0 ? std::optional<int>(event.amount) : std::nullopt;
        if (!xValue && !batch.isEmpty()) {
            xValue = static_cast<int>(batch.size());
        }
        triggeredObjects.emplace(event.cardPtr(), event.attackerPtr(), event.newCardPtr(), event.damagedCardPtr(),
                                 event.damagedPlayer >= 0 || event.damagedCardPtr() != nullptr, batch, !batch.isEmpty(),
                                 xValue, event.produced, event.producedKnown, event.attackerZoneChanges >= 0);
    }
    auto refuse = [&out](Response_ValidTargets::Status status, const QString &reason) {
        out.set_status(status);
        out.set_reason(reason.toStdString());
    };
    if (spell->getFaceDown()) {
        refuse(Response_ValidTargets::UNSUPPORTED, QStringLiteral("face-down spells are resolved by hand"));
        return;
    }
    if (spell->isOfferedTrigger() && spell->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
        const QString svar = spell->getOfferedTriggerSvar().trimmed();
        if (svar == effecthandlers::kInitiativeUpkeepSvar || svar == effecthandlers::kInitiativeStealSvar ||
            svar == effecthandlers::kMonarchStealSvar || svar == effecthandlers::kCyclingDrawSvar ||
            svar == effecthandlers::kMonarchDrawSvar) {
            refuse(Response_ValidTargets::NO_TARGETS, QStringLiteral("this trigger has no target"));
            return;
        }
    }
    const FaceChoice lookup = chooseFace(library, spell);
    if (!lookup.script) {
        refuse(Response_ValidTargets::NO_SCRIPT, QStringLiteral("no card script for this card"));
        return;
    }
    if (lookup.face < 0) {
        refuse(Response_ValidTargets::UNSUPPORTED, QStringLiteral("split card: resolve the half you cast by hand"));
        return;
    }
    const rules::CardFace *svarsFace = &lookup.script->faces[lookup.face];
    const rules::CardFace &face = *svarsFace;
    QList<rules::ScriptAbility> links;
    Response_ValidTargets::Status status = Response_ValidTargets::OK;
    QString reason;
    bool hasTargetLink = false;
    if (spell->isOfferedAbility()) {
        const int index = spell->getOfferedAbility();
        if (index == rules::kGrantedAbilityOffer) {
            const GrantedAbilityLine granted = grantedAbilityLineOf(library, spell);
            if (!granted.face || granted.line.kind != QLatin1String("AB")) {
                refuse(Response_ValidTargets::UNSUPPORTED,
                       QStringLiteral("the ability this came from is no longer on its card"));
                return;
            }
            svarsFace = granted.face;
            hasTargetLink = targetedLinksInChain(*svarsFace, granted.line, spell, links, status, reason);
        } else {
            rules::ScriptAbility offered;
            if (!rules::AttachSpec::activatedAbility(face, index, offered) || offered.kind != QLatin1String("AB")) {
                refuse(Response_ValidTargets::UNSUPPORTED, QStringLiteral("this ability is no longer on the card"));
                return;
            }
            hasTargetLink = targetedLinksInChain(face, offered, spell, links, status, reason);
        }
    } else if (spell->isOfferedTrigger()) {
        const int index = spell->getOfferedTrigger();
        auto checkExecute = [&](const QString &execute) {
            if (execute.isEmpty() || !face.svars.contains(execute)) {
                refuse(Response_ValidTargets::NO_TARGETS, QStringLiteral("this trigger has no effect"));
                return false;
            }
            hasTargetLink = targetedLinksInChain(face, rules::ScriptAbility::parse(face.svars.value(execute)), spell,
                                                 links, status, reason);
            return true;
        };
        if (index == rules::kImmediateTriggerOffer) {
            if (!checkExecute(spell->getOfferedTriggerSvar().trimmed())) {
                return;
            }
        } else if (index == rules::kGrantedTriggerOffer) {
            // An AddTrigger$ grant's SVar, or `#T<n>` for a gained printed trigger (GainsTriggerAbsOf$).
            const rules::ScriptAbility triggerLine =
                grantedTriggerLineOf(face, spell->getOfferedTriggerSvar().trimmed());
            if (!triggerLine.isValid()) {
                refuse(Response_ValidTargets::NO_TARGETS, QStringLiteral("this trigger has no effect"));
                return;
            }
            if (!checkExecute(rules::ResolveTargetsLinkSpec(triggerLine).execute().trimmed())) {
                return;
            }
        } else if (rules::isEffectTriggerOffer(index)) {
            const EffectStatic *entry = nullptr;
            for (const EffectStatic &candidate : game->getEffectStatics()) {
                if (candidate.id == rules::effectIdOfOffer(index)) {
                    entry = &candidate;
                }
            }
            const QString triggerSvar = entry ? entry->triggers.value(rules::effectOrdinalOfOffer(index)) : QString();
            if (triggerSvar.isEmpty() || !face.svars.contains(triggerSvar)) {
                refuse(Response_ValidTargets::NO_TARGETS, QStringLiteral("this trigger has no effect"));
                return;
            }
            const rules::ScriptAbility triggerLine =
                entry->extraTurnDelayed
                    ? rules::extraTurnDelayedTriggerLine(face.svars.value(triggerSvar), entry->delayedExecute)
                    : rules::effectTriggerLine(face.svars.value(triggerSvar));
            if (!checkExecute(rules::ResolveTargetsLinkSpec(triggerLine).execute().trimmed())) {
                return;
            }
        } else if (rules::isSagaOffer(index)) {
            rules::ScriptAbility sagaLink;
            const QString why = rules::sagaOfferLink(face, index, &sagaLink);
            if (!why.isEmpty()) {
                refuse(Response_ValidTargets::UNSUPPORTED, why);
                return;
            }
            hasTargetLink = targetedLinksInChain(face, sagaLink, spell, links, status, reason);
        } else if (index >= 0 && index < face.triggers.size()) {
            if (!checkExecute(rules::ResolveTargetsLinkSpec(face.triggers[index]).execute().trimmed())) {
                return;
            }
        } else {
            refuse(Response_ValidTargets::UNSUPPORTED, QStringLiteral("the target of this trigger is chosen by hand"));
            return;
        }
    } else {
        hasTargetLink = targetedLinks(face, spell, links, status, reason);
    }
    if (!hasTargetLink || links.isEmpty()) {
        refuse(status, reason);
        return;
    }
    EffectPlanContext queryContext;
    queryContext.game = game;
    queryContext.caster = caster;
    queryContext.library = &library;
    queryContext.spell = const_cast<Server_Card *>(spell);
    queryContext.svars = &svarsFace->svars;
    queryContext.sourcePermanent = spell->getOfferedTriggerSource();
    queryContext.players = livePlayers(game);
    queryContext.targeted = true;
    queryContext.plannedAscend =
        !spell->isOfferedTrigger() && !spell->isOfferedAbility() && face.keywords.contains(QStringLiteral("Ascend")) &&
        !game->hasCitysBlessing(caster->getPlayerId()) && serverrules::countControlledPermanents(caster) >= 10;

    auto evaluateLink = [&](const rules::ScriptAbility &link, Response_ValidTargets &slotOut) {
        const rules::ResolveTargetsLinkSpec linkSpec{link};
        auto refuseSlot = [&slotOut](Response_ValidTargets::Status slotStatus, const QString &slotReason) {
            slotOut.set_status(slotStatus);
            slotOut.set_reason(slotReason.toStdString());
        };
        // U6-S: the range of this targeted link's targets, for the client's pick mode. An amount (X, Count$) is
        // worked out from the board as resolve() does; one that can't be worked out now keeps the default.
        const rules::TargetCountBounds bounds = rules::targetCountBounds(link);
        int minTargets = bounds.min;
        int maxTargets = bounds.max;
        for (const QString &key : bounds.amounts) {
            int computed = 0;
            const std::optional<int> atCast = castCorruptedTargetCount(spell, link, key, svarsFace->svars);
            if (atCast || effectsupport::amountOf(link, key, queryContext, &computed, QStringLiteral("1"))) {
                computed = atCast.value_or(computed);
                (key == QLatin1String("TargetMax") ? maxTargets : minTargets) = qMax(0, computed);
            }
        }
        if (linkSpec.hasDividedAsYouChoose()) {
            int divided = 0;
            if (effectsupport::amountOf(link, QStringLiteral("DividedAsYouChoose"), queryContext, &divided) &&
                divided > maxTargets) {
                maxTargets = divided; // a divided link needs one target per point it splits
            }
        }
        const int clampedMin = qMin(minTargets, maxTargets);
        slotOut.set_min_targets(clampedMin);
        slotOut.set_max_targets(maxTargets);
        // A registered family can answer the query itself; the shared TgtZone$ routing widens the rest.
        const QStringList otherZones = targetZonesOf(link);
        const QString valid = linkSpec.validTgts().trimmed();
        if (const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api)) {
            if (handler->legalTargets(link, queryContext, spell, slotOut)) {
                // The handler listed the stack objects its own selector takes; the shared target filters are
                // applied here so no handler offers one the resolve-time arrow check would drop.
                filterHandledStackTargets(link, queryContext, slotOut);
                rules::TargetSpec handlerSpec = rules::TargetSpec::parseWithSVars(valid, &svarsFace->svars, true);
                if (handlerSpec.cards.usesX() && !handlerSpec.cards.xVar.isEmpty()) {
                    int handlerX = 0;
                    gaplog::QuietProbe probe;
                    if (effectsupport::evalAmount(handlerSpec.cards.xVar, queryContext, &handlerX)) {
                        handlerSpec.cards.bindX(handlerX);
                    }
                }
                const QStringList fallbackZones =
                    handlerSpec.hasCards
                        ? (otherZones.isEmpty() ? QStringList{QLatin1String(ZoneNames::TABLE)} : otherZones)
                        : QStringList{};
                populateValidTargetsMetadata(game, library, caster, link, &handlerSpec, nullptr, clampedMin, maxTargets,
                                             fallbackZones, slotOut);
                return;
            }
        }
        rules::TargetSpec spec = rules::TargetSpec::parseWithSVars(valid, &svarsFace->svars, true);
        if (!spec.isSupported()) {
            refuseSlot(
                Response_ValidTargets::UNSUPPORTED,
                QStringLiteral("the target %1 is not understood yet").arg(spec.unsupported.join(QStringLiteral(", "))));
            return;
        }
        std::optional<int> targetX;
        if (spec.cards.usesX()) {
            int xVal = 0;
            gaplog::QuietProbe probe; // a probe: an unreadable value just leaves the query open
            // SELX: the variable the selector names (`cmcLEX`, `powerLTY`, `cmcLEFoo`), not only X.
            if (effectsupport::evalAmount(spec.cards.xVar.isEmpty() ? QStringLiteral("X") : spec.cards.xVar,
                                          queryContext, &xVal)) {
                targetX = xVal;
                spec.cards.bindX(xVal); // the handler path matches the selector without the targetX argument
            }
        }

        if (link.api == QLatin1String("Counter")) {
            const rules::CounterKinds counterKinds = rules::CounterKinds::parse(linkSpec.targetType());
            if (!counterKinds.isSupported()) {
                refuseSlot(Response_ValidTargets::UNSUPPORTED,
                           QStringLiteral("this kind of counter target is resolved by hand"));
                return;
            }
            const QString filter = linkSpec.targetValidTargeting().trimmed();
            if (!filter.isEmpty() && !parseTargetingFilter(filter).supported) {
                refuseSlot(Response_ValidTargets::UNSUPPORTED,
                           QStringLiteral("the target %1 is not understood yet").arg(filter));
                return;
            }
            // A counterspell targets spells on any player's stack, never a permanent or a player.
            slotOut.set_status(Response_ValidTargets::OK);
            for (Server_Player *player : livePlayers(game)) {
                Server_CardZone *stack = spec.hasCards ? player->getZones().value(ZoneNames::STACK) : nullptr;
                for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                    Server_Player *controller = nullptr;
                    QString ignored;
                    const Legality legality = stackTargetLegality(library, caster, spec, valid, card, spell, controller,
                                                                  ignored, targetX, &counterKinds);
                    if (legality == Legality::Illegal) {
                        continue;
                    }
                    Legality verdict = legality;
                    if (verdict == Legality::Legal) {
                        verdict = targetValidTargetingLegality(library, caster, link, card, controller, ignored);
                        if (verdict == Legality::Illegal) {
                            continue;
                        }
                    }
                    Response_ValidTargets::CardRef *ref =
                        verdict == Legality::Legal ? slotOut.add_legal_cards() : slotOut.add_unknown_cards();
                    ref->set_player_id(player->getPlayerId());
                    ref->set_card_id(card->getId());
                    ref->set_zone(ZoneNames::STACK);
                }
            }
            populateValidTargetsMetadata(game, library, caster, link, &spec, &counterKinds, clampedMin, maxTargets,
                                         QStringList{QLatin1String(ZoneNames::STACK)}, slotOut);
            return;
        }

        slotOut.set_status(Response_ValidTargets::OK);
        for (Server_Player *player : livePlayers(game)) {
            QString ignored;
            if (spec.players != rules::TargetSpec::None &&
                playerTargetLegality(spec, valid, caster, player, ignored, &library, spell) == Legality::Legal &&
                afterStackTargetLegality(library, link, &svarsFace->svars, caster, player, spell, ignored) ==
                    Legality::Legal) {
                slotOut.add_legal_player_ids(player->getPlayerId());
            }
            Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            if (!otherZones.isEmpty() && !otherZones.contains(QLatin1String(ZoneNames::TABLE))) {
                table = nullptr; // the link picks its target in another zone only
            }
            for (const Server_Card *card : spec.hasCards &&table ? table->getCards() : QList<Server_Card *>()) {
                Server_Player *controller = nullptr;
                const Legality legality = cardTargetLegality(library, caster, spec, valid, card, controller, ignored,
                                                             nullptr, otherZones, spell, targetX);
                if (legality == Legality::Illegal) {
                    continue;
                }
                Response_ValidTargets::CardRef *ref =
                    legality == Legality::Legal ? slotOut.add_legal_cards() : slotOut.add_unknown_cards();
                ref->set_player_id(player->getPlayerId());
                ref->set_card_id(card->getId());
            }
            for (const QString &zoneName : otherZones) {
                Server_CardZone *other = zoneName == QLatin1String(ZoneNames::TABLE) || !spec.hasCards
                                             ? nullptr
                                             : player->getZones().value(zoneName);
                for (const Server_Card *card : other ? other->getCards() : QList<Server_Card *>()) {
                    Server_Player *controller = nullptr;
                    Legality legality =
                        zoneName == QLatin1String(ZoneNames::STACK) && picksStackObjectWithTargets(link)
                            ? stackObjectWithTargetsLegality(library, caster, spec, valid, card, spell, nullptr,
                                                             otherZones, controller, ignored, targetX)
                            : cardTargetLegality(library, caster, spec, valid, card, controller, ignored, nullptr,
                                                 otherZones, spell, targetX);
                    // T5-TARGET-KEYS: a stack object offered to ChangeZone / CopySpellAbility must itself target
                    // what TargetValidTargeting$ names (Shell of the Last Kappa, Mirror Sheen).
                    if (legality == Legality::Legal && zoneName == QLatin1String(ZoneNames::STACK) &&
                        linkSpec.hasTargetValidTargeting() &&
                        (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("CopySpellAbility") ||
                         link.api == QLatin1String("ControlSpell"))) {
                        legality = targetValidTargetingLegality(library, caster, link, card, controller, ignored);
                    }
                    if (legality == Legality::Legal && zoneName == QLatin1String(ZoneNames::STACK) &&
                        !changeZoneStackTypeReason(link, caster, card, controller).isEmpty()) {
                        continue; // Spell.YouCtrl / Spell.OppCtrl: only the right controller's spells
                    }
                    if (legality == Legality::Illegal) {
                        continue;
                    }
                    Response_ValidTargets::CardRef *ref =
                        legality == Legality::Legal ? slotOut.add_legal_cards() : slotOut.add_unknown_cards();
                    ref->set_player_id(player->getPlayerId());
                    ref->set_card_id(card->getId());
                    ref->set_zone(zoneName.toStdString());
                }
            }
        }
        const QStringList fallbackZones =
            spec.hasCards ? (otherZones.isEmpty() ? QStringList{QLatin1String(ZoneNames::TABLE)} : otherZones)
                          : QStringList{};
        populateValidTargetsMetadata(game, library, caster, link, &spec, nullptr, clampedMin, maxTargets, fallbackZones,
                                     slotOut);
    };

    for (const rules::ScriptAbility &link : links) {
        Response_ValidTargets slotOut;
        evaluateLink(link, slotOut);
        if (slotOut.status() != Response_ValidTargets::OK) {
            refuse(slotOut.status(), QString::fromStdString(slotOut.reason()));
            out.clear_target_slots();
            return;
        }
        copyResponseToSlot(slotOut, wantsUniqueTargets(link), *out.add_target_slots());
    }
    copySlotToTopLevel(out.target_slots(0), out);
}
