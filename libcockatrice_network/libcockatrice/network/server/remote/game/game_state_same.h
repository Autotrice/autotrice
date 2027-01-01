#ifndef GAME_STATE_SAME_H
#define GAME_STATE_SAME_H

/// Field-by-field equality of captured state, for diffing two snapshots (undo-redesign doc, section 10 item 4).
///
/// The comparison of a type nobody wrote an operator== for answers "different" (never "equal"): the diff then keeps
/// that object in the delta, which costs memory but can never lose a change. Where a comparison below is written by
/// hand, the fields it names are listed in its comment. The long ones (TriggerEventRecord, CardRulesState,
/// OfferedMember, CopyMods, DepartedMemory) were generated from the field lists in server_card.h: a field added there
/// needs a line here (the state round-trip test catches one that matters).

#include "copy_origin.h"
#include "server_card_state.h"

#include <algorithm>
#include <concepts>
#include <libcockatrice/rules/mana_provenance.h>
#include <optional>

namespace gamestate
{

// Overloads for user types, declared first so the templates below find them.
inline bool same(const RememberedObject &a, const RememberedObject &b);
inline bool same(const CopyOriginPtr &a, const CopyOriginPtr &b);
inline bool same(const rules::RestrictedMana &a, const rules::RestrictedMana &b);
inline bool same(const TriggerEventRecord &a, const TriggerEventRecord &b);
inline bool same(const CardRulesState &a, const CardRulesState &b);
inline bool same(const OfferedMember &a, const OfferedMember &b);
inline bool same(const CardOfferState &a, const CardOfferState &b);
inline bool same(const CardRulesState::CopyMods &a, const CardRulesState::CopyMods &b);
inline bool same(const CardRulesState::DepartedMemory &a, const CardRulesState::DepartedMemory &b);
inline bool same(const CardRulesState::DepartedStats &a, const CardRulesState::DepartedStats &b);
inline bool same(const CardRef &a, const CardRef &b);

template <class T> bool same(const T &a, const T &b);
template <class T> bool same(const QList<T> &a, const QList<T> &b);
template <class K, class V> bool same(const QMap<K, V> &a, const QMap<K, V> &b);
template <class T> bool same(const std::optional<T> &a, const std::optional<T> &b);

/// Types with an operator== compare with it; anything else is "different" (see the file comment).
template <class T> bool same(const T &a, const T &b)
{
    if constexpr (requires {
                      { a == b } -> std::convertible_to<bool>;
                  }) {
        return a == b;
    } else {
        return false;
    }
}

template <class T> bool same(const QList<T> &a, const QList<T> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (qsizetype i = 0; i < a.size(); ++i) {
        if (!same(a.at(i), b.at(i))) {
            return false;
        }
    }
    return true;
}

template <class K, class V> bool same(const QMap<K, V> &a, const QMap<K, V> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (auto it = a.constBegin(); it != a.constEnd(); ++it) {
        const auto other = b.constFind(it.key());
        if (other == b.constEnd() || !same(it.value(), other.value())) {
            return false;
        }
    }
    return true;
}

template <class T> bool same(const std::optional<T> &a, const std::optional<T> &b)
{
    if (a.has_value() != b.has_value()) {
        return false;
    }
    return !a.has_value() || same(*a, *b);
}

/// By value: a restored record holds an equal origin, not the same object.
inline bool same(const CopyOriginPtr &a, const CopyOriginPtr &b)
{
    return a == b || (a && b && *a == *b);
}

/// RememberedObject: every field.
inline bool same(const RememberedObject &a, const RememberedObject &b)
{
    return a.card == b.card && a.cardId == b.cardId && a.zone == b.zone && a.zoneChanges == b.zoneChanges &&
           a.object == b.object && a.recorded == b.recorded && a.serial == b.serial;
}

inline bool same(const CardRef &a, const CardRef &b)
{
    return a.name == b.name && a.providerId == b.providerId;
}

/// RestrictedMana: the lots and the provenance, in order, each by kind and count.
inline bool same(const rules::RestrictedMana &a, const rules::RestrictedMana &b)
{
    const auto sameLot = [](const auto &x, const auto &y) { return x.count == y.count && x.sameKind(y); };
    return std::equal(a.lots().cbegin(), a.lots().cend(), b.lots().cbegin(), b.lots().cend(), sameLot) &&
           std::equal(a.provenance().cbegin(), a.provenance().cend(), b.provenance().cbegin(), b.provenance().cend(),
                      sameLot);
}

inline bool same(const TriggerEventRecord &a, const TriggerEventRecord &b)
{
    return same(a.departedCard, b.departedCard) && same(a.player, b.player) &&
           same(a.abilityController, b.abilityController) && same(a.cmc, b.cmc) && same(a.owner, b.owner) &&
           same(a.amount, b.amount) && same(a.addedCounterType, b.addedCounterType) &&
           same(a.rollHighest, b.rollHighest) && same(a.scryBottom, b.scryBottom) &&
           same(a.rememberedAmount, b.rememberedAmount) && same(a.returnedFromExile, b.returnedFromExile) &&
           same(a.opponentsAttacked, b.opponentsAttacked) && same(a.attackers, b.attackers) &&
           same(a.matchedAttackers, b.matchedAttackers) && same(a.card, b.card) && same(a.spell, b.spell) &&
           same(a.sourceSa, b.sourceSa) && same(a.activator, b.activator) && same(a.cardController, b.cardController) &&
           same(a.defendingPlayer, b.defendingPlayer) && same(a.defendingCardId, b.defendingCardId) &&
           same(a.defendingIsPlaneswalker, b.defendingIsPlaneswalker) &&
           same(a.attackerController, b.attackerController) && same(a.damagedPlayer, b.damagedPlayer) &&
           same(a.damagedCard, b.damagedCard) && same(a.damagedCardZoneChanges, b.damagedCardZoneChanges) &&
           same(a.cardLki, b.cardLki) && same(a.cardIsSource, b.cardIsSource) &&
           same(a.cardLkiController, b.cardLkiController) && same(a.cardCopyOrigin, b.cardCopyOrigin) &&
           same(a.cardZoneChanges, b.cardZoneChanges) && same(a.newCard, b.newCard) &&
           same(a.newCardZoneChanges, b.newCardZoneChanges) && same(a.attacker, b.attacker) &&
           same(a.attackerZoneChanges, b.attackerZoneChanges) && same(a.blocker, b.blocker) &&
           same(a.blockerZoneChanges, b.blockerZoneChanges) && same(a.blockerController, b.blockerController) &&
           same(a.damageSource, b.damageSource) && same(a.damageSourceZoneChanges, b.damageSourceZoneChanges) &&
           same(a.damageSourceController, b.damageSourceController) && same(a.causeController, b.causeController) &&
           same(a.batch, b.batch) && same(a.batchZoneChanges, b.batchZoneChanges) &&
           same(a.eventAttackers, b.eventAttackers) && same(a.eventAttackerZoneChanges, b.eventAttackerZoneChanges) &&
           same(a.eventBlockers, b.eventBlockers) && same(a.eventBlockerZoneChanges, b.eventBlockerZoneChanges) &&
           same(a.eventSources, b.eventSources) && same(a.eventSourceZoneChanges, b.eventSourceZoneChanges) &&
           same(a.eventTargets, b.eventTargets) && same(a.eventTargetZoneChanges, b.eventTargetZoneChanges) &&
           same(a.eventTargetPlayers, b.eventTargetPlayers) && same(a.produced, b.produced) &&
           same(a.producedKnown, b.producedKnown) && same(a.votedSame, b.votedSame) && same(a.votedDiff, b.votedDiff);
}

inline bool same(const CardRulesState &a, const CardRulesState &b)
{
    // Left out on purpose: eotBuffsReported, grantedKeywordsReported, manaReported and the attack-requirement markers
    // (shown and reported) only say what clients were told, and a card that differs in nothing else must not become
    // part of an undo entry. Stamps and caches are left out too: controlStamp and stackStamp only order timestamps,
    // spendMatchesPrintedCost is a cached payment fact, and combatBlockSnapshot is a cached snapshot of a cost check.
    if (!same(a.chosenNames, b.chosenNames)) { // EXCLUDE-CHOSEN: the names a permanent has chosen
        return false;
    }
    return same(a.activeFace, b.activeFace) && same(a.summoningSick, b.summoningSick) &&
           same(a.hasteReported, b.hasteReported) && same(a.exiledByReported, b.exiledByReported) &&
           same(a.damage, b.damage) && same(a.copyOf, b.copyOf) && same(a.departedCopyOf, b.departedCopyOf) &&
           same(a.departedZoneChanges, b.departedZoneChanges) && same(a.departedAttachedTo, b.departedAttachedTo) &&
           same(a.departedAttachedToZoneChanges, b.departedAttachedToZoneChanges) &&
           same(a.departedAttachedToHostZoneChanges, b.departedAttachedToHostZoneChanges) &&
           same(a.copyMods, b.copyMods) && same(a.tempCopy, b.tempCopy) &&
           same(a.tempCopyDuration, b.tempCopyDuration) && same(a.tempBeforeCopyOf, b.tempBeforeCopyOf) &&
           same(a.tempBeforeNote, b.tempBeforeNote) && same(a.tempBeforeMods, b.tempBeforeMods) &&
           same(a.etbReplacementApplied, b.etbReplacementApplied) && same(a.etbCountersApplied, b.etbCountersApplied) &&
           same(a.enteredWith, b.enteredWith) && same(a.monstrous, b.monstrous) && same(a.ringBearer, b.ringBearer) &&
           same(a.gainedTriggers, b.gainedTriggers) && same(a.chosenType, b.chosenType) &&
           same(a.chosenColor, b.chosenColor) && same(a.notedMana, b.notedMana) && same(a.chosenName, b.chosenName) &&
           a.chosenNameSecret == b.chosenNameSecret && same(a.chosenMode, b.chosenMode) &&
           same(a.chosenPlayerId, b.chosenPlayerId) && same(a.chosenNumber, b.chosenNumber) &&
           same(a.chosenNumberSecret, b.chosenNumberSecret) && same(a.pendingEnterDraw, b.pendingEnterDraw) &&
           same(a.chosenParity, b.chosenParity) && a.chosenParitySequence == b.chosenParitySequence &&
           same(a.pairedWith, b.pairedWith) && same(a.charmPicks, b.charmPicks) && same(a.chosenCards, b.chosenCards) &&
           same(a.imprintedCards, b.imprintedCards) && same(a.rememberedCards, b.rememberedCards) &&
           same(a.rememberedPlayers, b.rememberedPlayers) && same(a.rememberedKnown, b.rememberedKnown) &&
           same(a.rememberedMissed, b.rememberedMissed) && same(a.departedMemory, b.departedMemory) &&
           same(a.departedStats, b.departedStats) && same(a.notedCards, b.notedCards) &&
           same(a.castFromZone, b.castFromZone) && same(a.castTaxOwed, b.castTaxOwed) &&
           same(a.castInOwnMainPhase, b.castInOwnMainPhase) && same(a.castOption, b.castOption) &&
           same(a.castOptionExilesOnLeave, b.castOptionExilesOnLeave) &&
           same(a.castOptionLeaveReason, b.castOptionLeaveReason) && same(a.madness, b.madness) &&
           same(a.foretoldEpoch, b.foretoldEpoch) && same(a.foretoldGrantedCost, b.foretoldGrantedCost) &&
           same(a.plottedEpoch, b.plottedEpoch) && same(a.faceDownBy, b.faceDownBy) &&
           same(a.suspendCastBy, b.suspendCastBy) && same(a.exileInsteadOfGrave, b.exileInsteadOfGrave) &&
           same(a.escapeCast, b.escapeCast) && same(a.spellResolved, b.spellResolved) &&
           same(a.enteredCastFrom, b.enteredCastFrom) && same(a.enteredAnnouncedCounts, b.enteredAnnouncedCounts) &&
           same(a.castModes, b.castModes) && same(a.castModesChosen, b.castModesChosen) &&
           same(a.extraCostChoice, b.extraCostChoice) && same(a.announcedNumber, b.announcedNumber) &&
           same(a.announcedCounts, b.announcedCounts) && same(a.splicedCardIds, b.splicedCardIds) &&
           same(a.splicedCardNames, b.splicedCardNames) && same(a.spliceChosen, b.spliceChosen) &&
           same(a.unearthed, b.unearthed) && same(a.xPaid, b.xPaid) && same(a.manaSpent, b.manaSpent) &&
           same(a.costCountersRemoved, b.costCountersRemoved) && same(a.costRollResult, b.costRollResult) &&
           same(a.costRollName, b.costRollName) && same(a.convoked, b.convoked) &&
           same(a.convokedObjects, b.convokedObjects) && same(a.spentFrom, b.spentFrom) &&
           same(a.altCostPaid, b.altCostPaid) && same(a.cleaveCast, b.cleaveCast) &&
           same(a.altCostKind, b.altCostKind) && same(a.timesKicked, b.timesKicked) &&
           same(a.timesReplicated, b.timesReplicated) && same(a.timesCostRepeated, b.timesCostRepeated) &&
           same(a.optionalCostPaid, b.optionalCostPaid) && same(a.bargained, b.bargained) &&
           same(a.teamwork, b.teamwork) && same(a.giftPromisedTo, b.giftPromisedTo) &&
           same(a.rolledResults, b.rolledResults) && same(a.storedDice, b.storedDice) &&
           same(a.randomChoiceOffers, b.randomChoiceOffers) && same(a.vanishedTargets, b.vanishedTargets) &&
           same(a.vanishedFacts, b.vanishedFacts) && same(a.buybackPaid, b.buybackPaid) &&
           same(a.exiledByPlayerId, b.exiledByPlayerId) && same(a.surveilledEpoch, b.surveilledEpoch) &&
           same(a.evoked, b.evoked) && same(a.surged, b.surged) && same(a.blitzed, b.blitzed) &&
           same(a.mayFlashSacrificed, b.mayFlashSacrificed) && same(a.dashed, b.dashed) &&
           same(a.impended, b.impended) && same(a.bestowed, b.bestowed) && same(a.prototyped, b.prototyped) &&
           same(a.warped, b.warped) && same(a.webSlinged, b.webSlinged) && same(a.overloaded, b.overloaded) &&
           same(a.mutateCast, b.mutateCast) && same(a.paidSacrificed, b.paidSacrificed) &&
           same(a.paidDiscarded, b.paidDiscarded) && same(a.paidExiled, b.paidExiled) &&
           same(a.paidRevealed, b.paidRevealed) && same(a.paidReturned, b.paidReturned) &&
           same(a.paidTapped, b.paidTapped) && same(a.devoured, b.devoured) &&
           same(a.paidTappedObjects, b.paidTappedObjects) && same(a.paidSacrificedObjects, b.paidSacrificedObjects) &&
           same(a.paidDiscardedObjects, b.paidDiscardedObjects) && same(a.paidExiledObjects, b.paidExiledObjects) &&
           same(a.loyaltyPaidEpoch, b.loyaltyPaidEpoch) && same(a.loyaltyPaidCount, b.loyaltyPaidCount) &&
           same(a.activationEpoch, b.activationEpoch) && same(a.activationCounts, b.activationCounts) &&
           same(a.gameActivationCounts, b.gameActivationCounts) &&
           same(a.activationCountedEpoch, b.activationCountedEpoch) && same(a.activationCounted, b.activationCounted) &&
           same(a.activationCountedEffectKey, b.activationCountedEffectKey) && same(a.resolving, b.resolving) &&
           same(a.phasedOut, b.phasedOut) && same(a.phasedOutIndirectly, b.phasedOutIndirectly) &&
           same(a.phasedOutHeld, b.phasedOutHeld) && same(a.doesntUntapOnce, b.doesntUntapOnce) &&
           same(a.exerted, b.exerted) && same(a.returnAtUntap, b.returnAtUntap) && same(a.renowned, b.renowned) &&
           same(a.enterHaste, b.enterHaste) && same(a.tributePaid, b.tributePaid) &&
           same(a.tributeDeclined, b.tributeDeclined) && same(a.saddledEpoch, b.saddledEpoch) &&
           same(a.saddlerEpoch, b.saddlerEpoch) && same(a.saddledMountIds, b.saddledMountIds) &&
           same(a.crewedEpoch, b.crewedEpoch) && same(a.pendingCrewCount, b.pendingCrewCount) &&
           same(a.suspected, b.suspected) && same(a.prepared, b.prepared) && same(a.solved, b.solved) &&
           same(a.plotted, b.plotted) && same(a.harnessed, b.harnessed) && same(a.unlockedDoors, b.unlockedDoors) &&
           same(a.zoneChanges, b.zoneChanges) && same(a.timestamp, b.timestamp) &&
           same(a.defaultControllerId, b.defaultControllerId) && same(a.exhausted, b.exhausted) &&
           same(a.exhaustKey, b.exhaustKey) && same(a.exhaustSourceZoneChanges, b.exhaustSourceZoneChanges) &&
           same(a.offeredSourceZoneChanges, b.offeredSourceZoneChanges) &&
           same(a.offeredSourceOnBattlefield, b.offeredSourceOnBattlefield) &&
           same(a.offeredSourceSerial, b.offeredSourceSerial) && same(a.offeredChosenNumber, b.offeredChosenNumber) &&
           same(a.offeredSourceFacts, b.offeredSourceFacts) && same(a.mayLookFaceDownPlayers, b.mayLookFaceDownPlayers);
}

inline bool same(const OfferedMember &a, const OfferedMember &b)
{
    return same(a.event, b.event) && same(a.source, b.source) && same(a.xPaid, b.xPaid) &&
           same(a.originId, b.originId) && same(a.chosenPlayerId, b.chosenPlayerId) &&
           same(a.chosenNumber, b.chosenNumber) && same(a.sourceZoneChanges, b.sourceZoneChanges) &&
           same(a.sourceOnBattlefield, b.sourceOnBattlefield) && same(a.sourceSerial, b.sourceSerial);
}

/// CardOfferState: every field.
inline bool same(const CardOfferState &a, const CardOfferState &b)
{
    return same(a.offeredTrigger, b.offeredTrigger) && same(a.offeredTriggerSvar, b.offeredTriggerSvar) &&
           same(a.offeredTriggerSource, b.offeredTriggerSource) && same(a.offeredEvent, b.offeredEvent) &&
           same(a.spawnerEvent, b.spawnerEvent) && same(a.spawnerEventSet, b.spawnerEventSet) &&
           same(a.offeredQueue, b.offeredQueue) && same(a.offeredOriginId, b.offeredOriginId) &&
           same(a.offeredChosenPlayerId, b.offeredChosenPlayerId) && same(a.offeredAbility, b.offeredAbility) &&
           same(a.riderActivationIndex, b.riderActivationIndex) &&
           same(a.offeredActivationKinds, b.offeredActivationKinds) && same(a.offeredCantCopy, b.offeredCantCopy) &&
           same(a.originalHost, b.originalHost);
}

inline bool same(const CardRulesState::CopyMods &a, const CardRulesState::CopyMods &b)
{
    return same(a.addTypes, b.addTypes) && same(a.addKeywords, b.addKeywords) && same(a.setsColor, b.setsColor) &&
           same(a.colors, b.colors) && same(a.noManaCost, b.noManaCost) && same(a.addColors, b.addColors) &&
           same(a.removeCardTypes, b.removeCardTypes) && same(a.removeSubTypes, b.removeSubTypes) &&
           same(a.setsCreatureTypes, b.setsCreatureTypes) && same(a.creatureTypes, b.creatureTypes) &&
           same(a.setsPower, b.setsPower) && same(a.setsToughness, b.setsToughness) && same(a.newName, b.newName) &&
           same(a.nonLegendary, b.nonLegendary) && same(a.power, b.power) && same(a.toughness, b.toughness) &&
           same(a.grantedAbility, b.grantedAbility) && same(a.copyTokenScript, b.copyTokenScript) &&
           same(a.copyFace, b.copyFace) && same(a.earlierTypes, b.earlierTypes);
}

inline bool same(const CardRulesState::DepartedMemory &a, const CardRulesState::DepartedMemory &b)
{
    return same(a.zoneChanges, b.zoneChanges) && same(a.cards, b.cards) && same(a.imprinted, b.imprinted) &&
           same(a.players, b.players) && same(a.known, b.known);
}

inline bool same(const CardRulesState::DepartedStats &a, const CardRulesState::DepartedStats &b)
{
    return same(a.zoneChanges, b.zoneChanges) && same(a.powerKnown, b.powerKnown) && same(a.power, b.power) &&
           same(a.toughness, b.toughness) && same(a.countersKnown, b.countersKnown) && same(a.counters, b.counters);
}

} // namespace gamestate

#endif
