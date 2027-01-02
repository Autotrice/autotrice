/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#include "server_card.h"

#include "../server.h"
#include "../server_room.h"
#include "game/server_abstract_player.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/event_set_card_attr.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_cardcounter.pb.h"
#include "libcockatrice/utility/card_ref.h"
#include "server_annotation.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_eval_cache.h"
#include "server_exile_by.h"
#include "server_game.h"
#include "server_keyword_statics.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <QMapIterator>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QVariant>
#include <QtGlobal>
#include <atomic>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/utility/clamped_arithmetic.h>
#include <libcockatrice/utility/counter_limits.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <string>

namespace
{
quintptr nextCardSerial()
{
    static std::atomic<quintptr> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
} // namespace

Server_Card::Server_Card(const CardRef &cardRef, int _id, int _coord_x, int _coord_y, Server_CardZone *_zone)
    : zone(_zone), id(_id), serial(nextCardSerial()), coord_x(_coord_x), coord_y(_coord_y), cardRef(cardRef),
      tapped(false), attacking(false), facedown(false), ptOverride(false), destroyOnZoneChange(false),
      doesntUntap(false), commander(false), parentCard(nullptr), enchantedPlayerId(-1), enchantedGraveCardId(-1),
      enchantedGraveOwnerId(-1), enchantedGraveZoneChanges(-1), enchantedGraveHostObject(0), stashedCard(nullptr)
{
}

Server_Card::~Server_Card()
{
    // setParentCard(0) leads to the item being removed from our list, so we can't iterate properly
    while (!attachedCards.isEmpty()) {
        attachedCards.first()->setParentCard(nullptr);
    }

    if (parentCard) {
        parentCard->removeAttachedCard(this);
    }

    if (stashedCard) {
        stashedCard->deleteLater();
        stashedCard = nullptr;
    }

    // Merged components are owned like a stashed card: they are in no zone, so nothing else frees them.
    for (Server_Card *merged : mergedCards) {
        if (merged) {
            merged->deleteLater();
        }
    }
    mergedCards.clear();
    mergedTop = 0;
}

void Server_Card::setMergedTop(int top)
{
    mergedTop = qBound(0, top, int(mergedCards.size()));
}

Server_Card *Server_Card::mergedComponent(int index) const
{
    if (index <= 0) {
        return const_cast<Server_Card *>(this);
    }
    return index <= mergedCards.size() ? mergedCards.at(index - 1) : nullptr;
}

Server_Card *Server_Card::mergedTopCard() const
{
    return mergedComponent(mergedTop);
}

Server_Card *Server_Card::takeLastMergedCard()
{
    if (mergedCards.isEmpty()) {
        return nullptr;
    }
    Server_Card *card = mergedCards.takeLast();
    // The top can only be a component that still exists.
    mergedTop = qMin(mergedTop, int(mergedCards.size()));
    return card;
}

QList<Server_Card *> Server_Card::takeMergedCards()
{
    QList<Server_Card *> cards = mergedCards;
    mergedCards.clear();
    mergedTop = 0;
    return cards;
}

void Server_Card::resetState(bool keepAnnotations)
{
    counters.clear();
    counterTypes.clear();
    setTapped(false);
    setAttacking(false);
    setPT(QString());
    setBasePT(QString());
    setPtOverride(false);
    setManualPtDelta(0, 0);
    if (!keepAnnotations) {
        setAnnotation(QString());
    }
    setDoesntUntap(false);
    lastTablePlayerId = -1;
    rules.resetPermanent(keepAnnotations);
}

void Server_Card::setOfferedAbility(int index, Server_Card *source, bool keepZoneChanges)
{
    offerMut().offeredAbility = index;
    offerMut().offeredTriggerSource = source;
    if (!keepZoneChanges) {
        rules.offeredSourceZoneChanges = source ? source->getZoneChanges() : -1;
        rules.offeredSourceSerial = source ? source->getSerial() : 0;
        rules.offeredSourceOnBattlefield =
            source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        rules.offeredChosenNumber = source ? source->getChosenNumber() : std::nullopt;
    }
    offerMut().offeredChosenPlayerId = source ? source->getChosenPlayerId() : -1;
}

void Server_Card::setOfferedTrigger(int index, Server_Card *source, bool keepZoneChanges)
{
    offerMut().offeredTrigger = index;
    offerMut().offeredTriggerSource = source;
    if (!keepZoneChanges) {
        rules.offeredSourceZoneChanges = source ? source->getZoneChanges() : -1;
        rules.offeredSourceSerial = source ? source->getSerial() : 0;
        rules.offeredSourceOnBattlefield =
            source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        rules.offeredChosenNumber = source ? source->getChosenNumber() : std::nullopt;
    }
    offerMut().offeredChosenPlayerId = source ? source->getChosenPlayerId() : -1;
}

QStringList CardRulesState::CopyTypeChange::addedWords() const
{
    return addTypes.join(QLatin1Char(' ')).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

void CardRulesState::CopyTypeChange::changeTypes(QStringList &types) const
{
    rules::applyTypeChange(types, removeCardTypes, removeSubTypes, setsCreatureTypes, addedWords() + creatureTypes,
                           false);
    if (nonLegendary) {
        types.removeAll(QStringLiteral("Legendary"));
    }
}

void CardRulesState::CopyMods::applyToTypes(QStringList &types) const
{
    for (const CopyTypeChange &earlier : earlierTypes) {
        earlier.changeTypes(types);
    }
    changeTypes(types);
}

CardRulesState::CopyMods CardRulesState::CopyMods::withExceptions(const CopyMods &next) const
{
    CopyMods out = *this;
    CopyTypeChange &types = out;
    const CopyTypeChange &nextTypes = next;
    const bool onlyAdds = !nextTypes.removeCardTypes && !nextTypes.removeSubTypes && !nextTypes.setsCreatureTypes;
    const bool legendaryAgain = types.nonLegendary && nextTypes.addedWords().contains(QStringLiteral("Legendary"));
    if (!types.changesTypes()) {
        types = nextTypes;
    } else if (onlyAdds && !legendaryAgain && !types.removeCardTypes) {
        // More types on top of the ones before: one list says the same.
        for (const QString &type : nextTypes.addTypes) {
            if (!types.addTypes.contains(type)) {
                types.addTypes.append(type);
            }
        }
        types.nonLegendary = types.nonLegendary || nextTypes.nonLegendary;
    } else if (nextTypes.changesTypes()) {
        out.earlierTypes.append(types);
        types = nextTypes;
    }
    for (const QString &keyword : next.addKeywords) {
        if (!out.addKeywords.contains(keyword)) {
            out.addKeywords.append(keyword);
        }
    }
    if (next.setsColor) {
        // "except it's green": the colours the copy before added are replaced too.
        out.setsColor = true;
        out.colors = next.colors;
        out.addColors.clear();
    }
    for (const QString &color : next.addColors) {
        if (!out.addColors.contains(color)) {
            out.addColors.append(color);
        }
    }
    out.noManaCost = out.noManaCost || next.noManaCost;
    if (next.setsPower) {
        out.setsPower = true;
        out.power = next.power;
    }
    if (next.setsToughness) {
        out.setsToughness = true;
        out.toughness = next.toughness;
    }
    if (!next.newName.isEmpty()) {
        out.newName = next.newName;
    }
    if (!next.grantedAbility.isEmpty()) {
        QStringList lines = out.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : next.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (!lines.contains(line)) {
                lines.append(line);
            }
        }
        out.grantedAbility = lines.join(QLatin1Char('\n'));
    }
    return out;
}

CardRulesState::CopyTypeChange CardRulesState::CopyMods::shownTypeChange() const
{
    CopyTypeChange shown;
    for (const CopyTypeChange &change : earlierTypes + QList<CopyTypeChange>{*this}) {
        const QStringList added = change.addedWords();
        // What the copies before added goes as the copied types do.
        QStringList kept = shown.addTypes + shown.creatureTypes;
        rules::applyTypeChange(kept, change.removeCardTypes, change.removeSubTypes, change.setsCreatureTypes, added,
                               false);
        const auto gone = [&kept](const QString &type) { return !kept.contains(type); };
        shown.addTypes.removeIf(gone);
        shown.creatureTypes.removeIf(gone);
        for (const QString &type : added) {
            if (!shown.addTypes.contains(type)) {
                shown.addTypes.append(type);
            }
        }
        if (change.setsCreatureTypes) {
            shown.creatureTypes = change.creatureTypes;
        }
        shown.setsCreatureTypes = !shown.creatureTypes.isEmpty() || change.setsCreatureTypes;
        shown.removeCardTypes = shown.removeCardTypes || change.removeCardTypes;
        shown.removeSubTypes = shown.removeSubTypes || change.removeSubTypes;
        if (change.nonLegendary) {
            shown.nonLegendary = true;
            shown.addTypes.removeAll(QStringLiteral("Legendary"));
        } else if (added.contains(QStringLiteral("Legendary"))) {
            shown.nonLegendary = false;
        }
    }
    return shown;
}

void CardRulesState::resetPermanent(bool keepAnnotations)
{
    if (!keepAnnotations) {
        chosenType.clear();
        chosenColor.clear();
        notedMana.clear();
        chosenName.clear();
        chosenNameSecret = false;
        chosenNames.clear();
        chosenNumber.reset();
        chosenNumberSecret = false;
        chosenParity.clear();
        chosenParitySequence = 0;
        chosenMode.clear();
        chosenPlayerId = -1;
    }
    // A leaves-the-battlefield trigger reads what the permanent knew as it left; keep it before it is cleared.
    if (rememberedKnown || !rememberedCards.isEmpty() || !rememberedPlayers.isEmpty() || !imprintedCards.isEmpty()) {
        constexpr int kKeptDepartures = 4;
        departedMemory.append({zoneChanges, rememberedCards, imprintedCards, rememberedPlayers, rememberedKnown});
        while (departedMemory.size() > kKeptDepartures) {
            departedMemory.removeFirst();
        }
    }
    chosenCards.clear();             // A new object as far as the rules are concerned
    pairedWith = RememberedObject{}; // A new object is paired with nothing
    charmPicks.clear();
    imprintedCards.clear();
    rememberedCards.clear(); //
    rememberedPlayers.clear();
    rememberedKnown = false;
    rememberedMissed = false; //
    notedCards.clear();
    mayLookFaceDownPlayers.clear(); // A new object is shown to nobody
    summoningSick = false;
    controlStamp = 0;
    hasteReported = false;
    eotBuffsReported.clear();
    grantedKeywordsReported.clear();
    attackGoadedBy.clear();
    attackGoadedByIds.clear();
    attackMustAttack = false;
    attackGoadedByReported.clear();
    attackMustAttackReported = false;
    manaReported = {};
    manaReportedValid = false;
    doesntUntapOnce = false;
    damage = 0;
    activeFace.clear();
    departedCopyOf = copyOf; // The reset runs before the move counts, so this is the leaving event's count
    departedZoneChanges = zoneChanges;
    copyOf.clear();
    copyMods = {};
    tempCopy = false;
    tempCopyDuration = {};
    tempBeforeCopyOf.clear();
    tempBeforeNote.clear();
    tempBeforeMods = {};
    etbReplacementApplied = false;
    etbCountersApplied = false;
    enteredWith.clear();
    monstrous = false;
    ringBearer = false;
    gainedTriggers.clear();
    phasedOut = false;
    phasedOutIndirectly = false;
    phasedOutHeld = false;
    exerted = false;
    returnAtUntap = false;
    renowned = false;
    enterHaste = false;
    tributePaid = false; // A new object was not paid tribute
    tributeDeclined = false;
    saddledEpoch = -1;
    saddlerEpoch = -1;
    saddledMountIds.clear();
    crewedEpoch = -1;
    pendingCrewCount = 0;
    suspected = false;
    prepared = false;
    solved = false;                 // A new object is not solved
    plotted = false;                // nor plotted
    harnessed = false;              // nor harnessed
    faceDownBy = FaceDownBy::Other; // a new object was not cloaked or cast for its disguise cost
    unlockedDoors.clear();
    pendingEnterDraw.reset();
    offeredSourceFacts.reset();
    offeredSourceOnBattlefield = false;
    offeredSourceSerial = 0;
    timestamp = 0;
    defaultControllerId = -1;
}

void CardRulesState::clearCastPayment()
{
    xPaid = -1;
    costCountersRemoved = -1;
    costRollResult = -1;
    costRollName.clear();
    manaSpent.clear();
    convoked = -1;
    convokedObjects.clear();
    spentFrom = {};
    altCostPaid = -1;
    cleaveCast = false;
    altCostKind.clear();
    timesKicked = -1;
    timesReplicated = -1;
    timesCostRepeated = -1;
    optionalCostPaid = -1;
    bargained = -1;
    teamwork = -1;
    giftPromisedTo = -2;
    buybackPaid = false;
    castAs_ = {};
    mayFlashSacrificed = false;
    paidSacrificed.reset();
    paidDiscarded.reset();
    paidExiled.reset();
    paidRevealed.reset();
    paidReturned.reset();
    paidTapped.reset();
    paidTappedObjects.clear();
    paidSacrificedObjects.clear();
    paidDiscardedObjects.clear();
    paidExiledObjects.clear();
    spendMatchesPrintedCost = false; // A new object's spend says nothing about the printed cost
}

void CardRulesState::clearCastChoices()
{
    castModes.clear();
    castModesChosen = false;
    extraCostChoice = -1;
    announcedNumber = -1;
    announcedCounts.clear();
    splicedCardIds.clear();
    splicedCardNames.clear();
    spliceChosen = false;
}

void CardRulesState::resetOnZoneChange(const QString &fromZone, const QString &toZone)
{
    rolledResults.clear();
    if (fromZone != toZone) {
        storedDice.clear(); // a reposition on the same zone keeps the object
    }
    randomChoiceOffers.clear();
    exiledByReported.clear();
    const bool toStack = toZone == ZoneNames::STACK;
    const bool toTable = toZone == ZoneNames::TABLE;
    if (fromZone != toZone) {
        ++zoneChanges; // a new object (rule 400.7)
        vanishedTargets = 0;
        vanishedFacts.clear();
        exiledByPlayerId = -1; // A new object was exiled by nobody yet
        surveilledEpoch = -1;
        exhausted.clear();              // EXHAUST: the new object has activated nothing
        mayLookFaceDownPlayers.clear(); // A look permission lasts only where it was granted
        pendingEnterDraw.reset();       // A draw planned for one entry is not the new object's (rule 400.7)
    }
    // Waiting in exile ends with any move; a madness cast lasts while the card stays on the stack.
    if (!toStack || (fromZone != toZone && madness == 1)) {
        madness = 0;
    }
    // A foretold card stays foretold in exile and while it is cast from there; any other move ends it.
    if (fromZone != toZone && !(fromZone == ZoneNames::EXILE && toStack)) {
        foretoldEpoch = -1;
        foretoldGrantedCost.clear();
    }
    // A plotted card stays plotted in exile and while it is cast from there; any other move ends it.
    if (fromZone != toZone && !(fromZone == ZoneNames::EXILE && toStack)) {
        plottedEpoch = -1;
    }
    // A suspend cast lasts while the spell resolves onto the battlefield; any other move ends it.
    if (fromZone != toZone && !(fromZone == ZoneNames::STACK && toTable)) {
        suspendCastBy = -1;
    }
    // Only lasts while the spell is on the stack.
    if (fromZone != toZone) {
        exileInsteadOfGrave = false;
        if (castAs_.mode == CastMode::Escape) {
            castAs_.mode = CastMode::Normal;
        }
        spellResolved = false;
    }
    // What a permanent was cast from survives the resolve (castFromZone is cleared just below).
    if (toTable && fromZone == ZoneNames::STACK) {
        enteredCastFrom = castFromZone;
        enteredAnnouncedCounts = announcedCounts;
    } else if (fromZone != toZone) {
        enteredCastFrom.clear();
        enteredAnnouncedCounts.clear();
    }
    // A card put on a stack from elsewhere is a new cast: X and the kicker are paid again. (The cast info itself is
    // set by Server_Player once the commander tax is known; any other destination clears it.)
    if (toStack && fromZone != ZoneNames::STACK) {
        clearCastPayment();
        clearCastChoices();
        castInOwnMainPhase = -1;
        castOption.clear();
        castOptionExilesOnLeave = false;
        castOptionLeaveReason.clear();
    } else if (!toStack) {
        clearCastChoices();
        castFromZone.clear();
        castTaxOwed = 0;
        castInOwnMainPhase = -1;
        castOption.clear();
        castOptionExilesOnLeave = false;
        castOptionLeaveReason.clear();
    }
    // The X it was cast with and what was paid are only read while it is on the stack or the battlefield.
    if (!toTable && !toStack) {
        clearCastPayment();
    }
    if (!toTable) {
        unearthed = false;
        phasedOut = false; // PHASING: leaving the battlefield ends it
        phasedOutIndirectly = false;
        phasedOutHeld = false;
        returnAtUntap = false;
        exerted = false;     // A new object is not exerted
        renowned = false;    // Nor renowned
        enterHaste = false;  // Nor does it have the haste it entered with
        tributePaid = false; // Nor was tribute paid for it
        tributeDeclined = false;
        saddledEpoch = -1;
        saddlerEpoch = -1; // A new object saddled nothing
        saddledMountIds.clear();
        crewedEpoch = -1;      // A new object was not crewed
        devoured.reset();      // nor did it devour anything
        pendingCrewCount = 0;  // and has no crew waiting to resolve
        suspected = false;     // A new object is not suspected
        prepared = false;      // Nor prepared
        solved = false;        // Nor solved
        plotted = false;       // nor plotted (a plotted card that leaves exile is no longer plotted)
        harnessed = false;     // nor harnessed
        unlockedDoors.clear(); // A new Room object has no unlocked door
        timestamp = 0;
        defaultControllerId = -1;
    }
    // The caller has already handed the count back to the source (if it was owed).
    if (activationCounted && !resolving && fromZone == ZoneNames::STACK && !toStack) {
        activationCounted = false;
        activationCountedEpoch = -1;
        activationCountedEffectKey.clear();
    }
    if (!resolving && fromZone == ZoneNames::STACK && !toStack) {
        exhaustKey.clear();
    }
    if (fromZone == ZoneNames::STACK && !toStack) {
        combatBlockSnapshot.reset();        // The snapshot belongs to the stack entry
        offeredSourceFacts.reset();         // LKI belongs to the stack entry
        offeredSourceOnBattlefield = false; // and so does whether the source was a permanent when it was made
        offeredSourceSerial = 0;
    }
}

void CardRulesState::resetOnEnterBattlefield()
{
    loyaltyPaidEpoch = -1; // a new permanent: no loyalty ability used yet
    loyaltyPaidCount = 0;
    clearActivations(); // a new permanent: no activations counted yet
}

void CardRulesState::clearActivations()
{
    activationEpoch = -1;
    activationCounts.clear();
    gameActivationCounts.clear();
}

namespace
{
// #4649: compile-time lifecycle policy guard for CardRulesState. Every field must appear in the structured binding
// and in exactly one policy bucket below, so adding or removing a field fails to compile here until its zone-change
// and reset policy (resetPermanent, clearCastPayment, clearCastChoices, resetOnZoneChange, resetOnEnterBattlefield,
// or explicitly kept/LKI/transient) is decided. Zero runtime overhead.
#define CARD_RULES_STATE_POLICY_FIELDS                                                                                 \
    activeFace, summoningSick, controlStamp, hasteReported, exiledByReported, eotBuffsReported,                        \
        grantedKeywordsReported, attackGoadedBy, attackGoadedByIds, attackMustAttack, attackGoadedByReported,          \
        attackMustAttackReported, manaReported, manaReportedValid, damage, copyOf, departedCopyOf,                     \
        departedZoneChanges, departedAttachedTo, departedAttachedToZoneChanges, departedAttachedToHostZoneChanges,     \
        copyMods, tempCopy, tempCopyDuration, tempBeforeCopyOf, tempBeforeNote, tempBeforeMods, etbReplacementApplied, \
        etbCountersApplied, enteredWith, monstrous, ringBearer, gainedTriggers, chosenType, chosenColor, notedMana,    \
        chosenPlayerId, chosenName, chosenNameSecret, chosenNames, chosenNumber, chosenNumberSecret, chosenParity,     \
        chosenParitySequence, pendingEnterDraw, chosenMode, pairedWith, charmPicks, chosenCards, imprintedCards,       \
        rememberedCards, rememberedPlayers, rememberedKnown, rememberedMissed, departedMemory, departedStats,          \
        notedCards, castFromZone, castTaxOwed, castInOwnMainPhase, castOption, castOptionExilesOnLeave,                \
        castOptionLeaveReason, madness, foretoldEpoch, foretoldGrantedCost, plottedEpoch, faceDownBy, suspendCastBy,   \
        exiledByPlayerId, surveilledEpoch, exileInsteadOfGrave, spellResolved, enteredCastFrom,                        \
        enteredAnnouncedCounts, castModes, castModesChosen, extraCostChoice, announcedNumber, announcedCounts,         \
        splicedCardIds, splicedCardNames, spliceChosen, unearthed, xPaid, costCountersRemoved, costRollResult,         \
        costRollName, manaSpent, convoked, convokedObjects, spendMatchesPrintedCost, spentFrom, altCostPaid,           \
        altCostKind, cleaveCast, timesKicked, timesReplicated, timesCostRepeated, optionalCostPaid, bargained,         \
        teamwork, giftPromisedTo, rolledResults, storedDice, randomChoiceOffers, vanishedTargets, vanishedFacts,       \
        buybackPaid, castAs_, mayFlashSacrificed, paidSacrificed, paidDiscarded, combatBlockSnapshot, paidExiled,      \
        paidRevealed, devoured, paidReturned, paidTapped, paidTappedObjects, paidSacrificedObjects,                    \
        paidDiscardedObjects, paidExiledObjects, loyaltyPaidEpoch, loyaltyPaidCount, activationEpoch,                  \
        activationCounts, gameActivationCounts, activationCountedEpoch, activationCounted, activationCountedEffectKey, \
        resolving, phasedOut, phasedOutIndirectly, phasedOutHeld, doesntUntapOnce, exerted, returnAtUntap, renowned,   \
        enterHaste, tributePaid, tributeDeclined, saddledEpoch, saddlerEpoch, saddledMountIds, crewedEpoch,            \
        pendingCrewCount, suspected, prepared, solved, plotted, harnessed, unlockedDoors, zoneChanges, timestamp,      \
        stackStamp, defaultControllerId, exhausted, exhaustKey, exhaustSourceZoneChanges, offeredSourceZoneChanges,    \
        offeredSourceOnBattlefield, offeredSourceSerial, offeredChosenNumber, offeredSourceFacts,                      \
        mayLookFaceDownPlayers

#define CARD_RULES_STATE_STRINGIFY_IMPL(...) #__VA_ARGS__
#define CARD_RULES_STATE_STRINGIFY(x) CARD_RULES_STATE_STRINGIFY_IMPL(x)

constexpr std::size_t countCsvFields(const char *csv)
{
    std::size_t count = 1;
    for (const char *p = csv; *p; ++p) {
        if (*p == ',') {
            ++count;
        }
    }
    return count;
}

template <class T>
concept HasAllCardRulesStatePolicyFields =
    requires(const T &s) { [](const T &x) { const auto &[CARD_RULES_STATE_POLICY_FIELDS] = x; }(s); };

static_assert(HasAllCardRulesStatePolicyFields<CardRulesState>,
              "CardRulesState gained or lost a field: classify it in resetPermanent, clearCastPayment, "
              "clearCastChoices, resetOnZoneChange, resetOnEnterBattlefield, or kept/LKI below");

struct CardRulesStatePolicy
{
    // resetPermanent(keepAnnotations == false)
    static auto permanentAnnotations(const CardRulesState &s)
    {
        return std::tie(s.chosenType, s.chosenColor, s.notedMana, s.chosenPlayerId, s.chosenName, s.chosenNameSecret,
                        s.chosenNames, s.chosenNumber, s.chosenNumberSecret, s.chosenParity, s.chosenParitySequence,
                        s.chosenMode);
    }
    // resetPermanent(keepAnnotations == true/false)
    static auto permanentCleared(const CardRulesState &s)
    {
        return std::tie(s.chosenCards, s.pairedWith, s.charmPicks, s.imprintedCards, s.rememberedCards,
                        s.rememberedPlayers, s.rememberedKnown, s.rememberedMissed, s.notedCards,
                        s.mayLookFaceDownPlayers, s.summoningSick, s.controlStamp, s.hasteReported, s.eotBuffsReported,
                        s.grantedKeywordsReported, s.attackGoadedBy, s.attackGoadedByIds, s.attackMustAttack,
                        s.attackGoadedByReported, s.attackMustAttackReported, s.manaReported, s.manaReportedValid,
                        s.doesntUntapOnce, s.damage, s.activeFace, s.copyOf, s.copyMods, s.tempCopy, s.tempCopyDuration,
                        s.tempBeforeCopyOf, s.tempBeforeNote, s.tempBeforeMods, s.etbReplacementApplied,
                        s.etbCountersApplied, s.enteredWith, s.monstrous, s.ringBearer, s.gainedTriggers, s.phasedOut,
                        s.phasedOutIndirectly, s.phasedOutHeld, s.exerted, s.returnAtUntap, s.renowned, s.enterHaste,
                        s.tributePaid, s.tributeDeclined, s.saddledEpoch, s.saddlerEpoch, s.saddledMountIds,
                        s.crewedEpoch, s.pendingCrewCount, s.suspected, s.prepared, s.solved, s.plotted, s.harnessed,
                        s.faceDownBy, s.unlockedDoors, s.pendingEnterDraw, s.offeredSourceFacts,
                        s.offeredSourceOnBattlefield, s.offeredSourceSerial, s.timestamp, s.defaultControllerId);
    }
    // Written or appended as last-known information on leaving / reset.
    static auto lastKnownInfo(const CardRulesState &s)
    {
        return std::tie(s.departedCopyOf, s.departedZoneChanges, s.departedAttachedTo, s.departedAttachedToZoneChanges,
                        s.departedAttachedToHostZoneChanges, s.departedMemory, s.departedStats);
    }
    // clearCastPayment()
    static auto castPayment(const CardRulesState &s)
    {
        return std::tie(s.xPaid, s.costCountersRemoved, s.costRollResult, s.costRollName, s.manaSpent, s.convoked,
                        s.convokedObjects, s.spendMatchesPrintedCost, s.spentFrom, s.altCostPaid, s.cleaveCast,
                        s.altCostKind, s.timesKicked, s.timesReplicated, s.timesCostRepeated, s.optionalCostPaid,
                        s.bargained, s.teamwork, s.giftPromisedTo, s.buybackPaid, s.castAs_, s.mayFlashSacrificed,
                        s.paidSacrificed, s.paidDiscarded, s.paidExiled, s.paidRevealed, s.paidReturned, s.paidTapped,
                        s.paidTappedObjects, s.paidSacrificedObjects, s.paidDiscardedObjects, s.paidExiledObjects);
    }
    // clearCastChoices()
    static auto castChoices(const CardRulesState &s)
    {
        return std::tie(s.castModes, s.castModesChosen, s.extraCostChoice, s.announcedNumber, s.announcedCounts,
                        s.splicedCardIds, s.splicedCardNames, s.spliceChosen);
    }
    // resetOnZoneChange() (not already listed above)
    static auto zoneChange(const CardRulesState &s)
    {
        return std::tie(s.rolledResults, s.storedDice, s.randomChoiceOffers, s.exiledByReported, s.vanishedTargets,
                        s.vanishedFacts, s.exiledByPlayerId, s.surveilledEpoch, s.exhausted, s.madness, s.foretoldEpoch,
                        s.foretoldGrantedCost, s.plottedEpoch, s.suspendCastBy, s.exileInsteadOfGrave, s.spellResolved,
                        s.enteredCastFrom, s.enteredAnnouncedCounts, s.castFromZone, s.castTaxOwed,
                        s.castInOwnMainPhase, s.castOption, s.castOptionExilesOnLeave, s.castOptionLeaveReason,
                        s.unearthed, s.devoured, s.activationCountedEpoch, s.activationCounted,
                        s.activationCountedEffectKey, s.exhaustKey, s.combatBlockSnapshot, s.offeredSourceZoneChanges);
    }
    // resetOnEnterBattlefield() / clearActivations()
    static auto enterBattlefield(const CardRulesState &s)
    {
        return std::tie(s.loyaltyPaidEpoch, s.loyaltyPaidCount, s.activationEpoch, s.activationCounts,
                        s.gameActivationCounts);
    }
    // Intentionally kept across reset (monotonic counter, stack stamp, token-scoped LKI/exhaust metadata, live flag).
    static auto keptOrTransient(const CardRulesState &s)
    {
        return std::tie(s.zoneChanges, s.stackStamp, s.exhaustSourceZoneChanges, s.offeredChosenNumber, s.resolving);
    }
};

template <class Tuple> constexpr std::size_t policySize = std::tuple_size_v<std::remove_cvref_t<Tuple>>;
constexpr std::size_t kCardRulesStateFieldCount =
    countCsvFields(CARD_RULES_STATE_STRINGIFY(CARD_RULES_STATE_POLICY_FIELDS));
constexpr std::size_t kCardRulesStatePolicyBucketSum =
    policySize<decltype(CardRulesStatePolicy::permanentAnnotations(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::permanentCleared(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::lastKnownInfo(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::castPayment(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::castChoices(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::zoneChange(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::enterBattlefield(std::declval<const CardRulesState &>()))> +
    policySize<decltype(CardRulesStatePolicy::keptOrTransient(std::declval<const CardRulesState &>()))>;
static_assert(kCardRulesStatePolicyBucketSum == kCardRulesStateFieldCount,
              "CardRulesState lifecycle policy buckets must cover every field");
#undef CARD_RULES_STATE_STRINGIFY
#undef CARD_RULES_STATE_STRINGIFY_IMPL
#undef CARD_RULES_STATE_POLICY_FIELDS
} // namespace

QString CardRulesState::chosenSummary() const
{
    QStringList parts;
    for (const QString &part :
         {chosenType, chosenColor, chosenNameSecret ? QString() : chosenName, chosenParity, chosenMode}) {
        if (!part.isEmpty()) {
            parts.append(part);
        }
    }
    if (chosenNumber && !chosenNumberSecret) {
        parts.append(QString::number(*chosenNumber));
    }
    return parts.join(QStringLiteral(", "));
}

void CardRulesState::fillInfo(ServerInfo_Card *info, bool faceDown, bool onBattlefield) const
{
    if (const QString chosen = chosenSummary(); !chosen.isEmpty()) {
        info->set_chosen(chosen.toStdString());
    }
    if (!copyOf.isEmpty()) {
        info->set_copy_of(copyOf.toStdString());
    }
    if (summoningSick && onBattlefield) {
        info->set_summoning_sick(true);
    }
    if (damage > 0) {
        info->set_damage(damage);
    }
    if (phasedOut && onBattlefield) {
        info->set_phased_out(true);
    }
    if (exerted && onBattlefield) {
        info->set_exerted(true);
    }
    if (suspected && onBattlefield) {
        info->set_suspected(true);
    }
    if (prepared && onBattlefield) {
        info->set_prepared(true);
    }
    if (onBattlefield && !faceDown) {
        for (const QString &door : unlockedDoors) {
            info->add_unlocked_doors(door.toStdString());
        }
    }
    if (!faceDown && !activeFace.isEmpty()) {
        info->set_active_face(activeFace.toStdString());
    }
}

void CardRulesState::restore(const CardRulesState &snap)
{
    // Kept live: the three fields restoreCardState compares against the snapshot and re-sends as attribute events
    // (restoring them silently here would make it see "no change" and clients would never hear), and `resolving`,
    // which belongs to the resolver running right now, not to the card's history.
    const QString liveActiveFace = activeFace;
    const bool liveSummoningSick = summoningSick;
    const bool liveHasteReported = hasteReported;
    const QString liveExiledByReported = exiledByReported;
    const QString liveEotBuffsReported = eotBuffsReported;
    const QStringList liveGrantedKeywordsReported = grantedKeywordsReported;
    const QStringList liveAttackGoadedBy = attackGoadedBy;
    const QList<int> liveAttackGoadedByIds = attackGoadedByIds;
    const bool liveAttackMustAttack = attackMustAttack;
    const QStringList liveAttackGoadedByReported = attackGoadedByReported;
    const bool liveAttackMustAttackReported = attackMustAttackReported;
    const ManaSummary liveManaReported = manaReported;
    const bool liveManaReportedValid = manaReportedValid;
    const int liveDamage = damage;
    const bool liveResolving = resolving;
    const bool livePhasedOut = phasedOut; // an undo never changes whether a permanent exists
    const bool livePhasedOutIndirectly = phasedOutIndirectly;
    const bool livePhasedOutHeld = phasedOutHeld;
    *this = snap;
    phasedOut = livePhasedOut;
    phasedOutIndirectly = livePhasedOutIndirectly;
    phasedOutHeld = livePhasedOutHeld;
    activeFace = liveActiveFace;
    summoningSick = liveSummoningSick;
    hasteReported = liveHasteReported;
    exiledByReported = liveExiledByReported;
    eotBuffsReported = liveEotBuffsReported;
    grantedKeywordsReported = liveGrantedKeywordsReported;
    attackGoadedBy = liveAttackGoadedBy;
    attackGoadedByIds = liveAttackGoadedByIds;
    attackMustAttack = liveAttackMustAttack;
    attackGoadedByReported = liveAttackGoadedByReported;
    attackMustAttackReported = liveAttackMustAttackReported;
    manaReported = liveManaReported;
    manaReportedValid = liveManaReportedValid;
    damage = liveDamage;
    resolving = liveResolving;
}

void Server_Card::resetOnZoneChange(const QString &fromZone, const QString &toZone, bool resetsCard)
{
    if (fromZone != toZone) {
        previousCardIds.clear(); // A new object (CR 400.7) has no controller to return to
    }
    const QString priorActiveFace = rules.activeFace;
    // CR 608.2h: keep the permanent's last known power, toughness and counters as it leaves the battlefield, keyed by
    // the zone-change count of this leaving (the count before the move).
    if (resetsCard && fromZone == ZoneNames::TABLE && toZone != ZoneNames::TABLE) {
        CardRulesState::DepartedStats stats;
        stats.zoneChanges = rules.zoneChanges;
        if (int p = 0, t = 0; rules::parsePT(getPT(), p, t)) {
            stats.powerKnown = true;
            stats.power = p;
            stats.toughness = t;
        }
        stats.countersKnown = true;
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            const QString type = getCounterType(it.key());
            if (it.value() > 0 && type.isEmpty()) {
                stats.countersKnown = false; // an unnamed counter may be of any kind
            }
            if (type.isEmpty() || it.value() <= 0) {
                continue;
            }
            const QString forge = type == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                  : type == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                   : type.toUpper();
            stats.counters[forge] += it.value();
        }
        constexpr int kKeptDepartures = 4;
        rules.departedStats.append(stats);
        while (rules.departedStats.size() > kKeptDepartures) {
            rules.departedStats.removeFirst();
        }
    }
    if (resetsCard) {
        resetState(toZone == ZoneNames::STACK);
    }
    // CR 123.5: stickers stay through every public zone; only a move to a hand or library removes them.
    if (toZone == ZoneNames::HAND || toZone == ZoneNames::DECK) {
        stickers.clear();
    }
    rules.resetOnZoneChange(fromZone, toZone);
    if (toZone != ZoneNames::TABLE) {
        forgetManaReported();
        lastTablePlayerId = -1;
    }
    // The same condition the caller clears parentCard under (a move within the same zone name, such as
    // gaining control of the enchanted permanent's controller, keeps the attachment).
    if (fromZone != toZone) {
        enchantedPlayerId = -1;
        enchantedGraveCardId = -1;
        enchantedGraveOwnerId = -1;
        enchantedGraveZoneChanges = -1;
        enchantedGraveHostObject = 0;
        hostLeftBattlefield = false;
    }
    // A face is only shown on the stack and the battlefield, and survives a move between them.
    const bool faceSurvives = (fromZone == ZoneNames::STACK || fromZone == ZoneNames::TABLE) &&
                              (toZone == ZoneNames::STACK || toZone == ZoneNames::TABLE);
    if (faceSurvives) {
        rules.activeFace = priorActiveFace;
    }
}

namespace
{
QList<Server_Card *> liveCards(const QList<RememberedObject> &list)
{
    QList<Server_Card *> out;
    for (const RememberedObject &each : list) {
        if (auto *card = qobject_cast<Server_Card *>(each.object.data())) {
            out.append(card);
        }
    }
    return out;
}

QList<Server_Card *> sameCards(const QList<RememberedObject> &list)
{
    QList<Server_Card *> out;
    for (const RememberedObject &each : list) {
        if (Server_Card *card = sameObject(each)) {
            out.append(card);
        }
    }
    return out;
}

QList<RememberedObject> records(const QList<Server_Card *> &cards)
{
    QList<RememberedObject> out;
    for (Server_Card *card : cards) {
        out.append(recordObject(card));
    }
    return out;
}
} // namespace

Server_Card *sameObject(const RememberedObject &object)
{
    auto *card = object.recorded ? qobject_cast<Server_Card *>(object.object.data()) : nullptr;
    if (card && object.serial != 0 && card->getSerial() != object.serial) {
        return nullptr;
    }
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != object.zone ||
        (object.zoneChanges >= 0 && card->getZoneChanges() != object.zoneChanges)) {
        return nullptr;
    }
    return card;
}

RememberedObject recordObject(Server_Card *card)
{
    RememberedObject out;
    out.card = card;
    out.cardId = card->getId();
    out.zone = card->getZone() ? card->getZone()->getName() : QString();
    out.zoneChanges = card->getZoneChanges();
    out.object = card;
    out.recorded = true;
    out.serial = card->getSerial();
    return out;
}

Server_Player *battlefieldHolder(const RememberedObject &object)
{
    const Server_Card *card = sameObject(object);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return zone && zone->getName() == QLatin1String(ZoneNames::TABLE) ? qobject_cast<Server_Player *>(zone->getPlayer())
                                                                      : nullptr;
}

bool followSubject(const RememberedObject &subject, Server_Player *&controller)
{
    if (subject.recorded) {
        controller = battlefieldHolder(subject);
    }
    return controller != nullptr;
}

QList<Server_Card *> Server_Card::getChosenCards() const
{
    return liveCards(rules.chosenCards);
}

QList<Server_Card *> Server_Card::getImprintedCards() const
{
    return sameCards(rules.imprintedCards); // A card that moved since is a new object
}

void Server_Card::setChosenCards(const QList<Server_Card *> &cards)
{
    rules.chosenCards = records(cards);
}

void Server_Card::setImprintedCards(const QList<Server_Card *> &cards)
{
    rules.imprintedCards = records(cards);
}

QList<Server_Card *> Server_Card::getRememberedCards() const
{
    return sameCards(rules.rememberedCards);
}

QList<Server_Card *> Server_Card::getRememberedCardsEvenMoved() const
{
    return liveCards(rules.rememberedCards);
}

std::optional<Server_Card::DepartedView> Server_Card::departedMemoryAt(int zoneChangesThen) const
{
    if (zoneChangesThen < 0) {
        return std::nullopt;
    }
    for (const CardRulesState::DepartedMemory &entry : rules.departedMemory) {
        if (entry.zoneChanges == zoneChangesThen) {
            return DepartedView{sameCards(entry.cards), sameCards(entry.imprinted), entry.players, entry.known};
        }
    }
    return std::nullopt;
}

const CardRulesState::DepartedStats *Server_Card::departedStatsAt(int zoneChangesThen) const
{
    if (zoneChangesThen < 0) {
        return nullptr;
    }
    for (int i = rules.departedStats.size() - 1; i >= 0; --i) {
        if (rules.departedStats.at(i).zoneChanges == zoneChangesThen) {
            return &rules.departedStats.at(i);
        }
    }
    return nullptr;
}

void Server_Card::setDepartedAttachedTo(Server_Card *host)
{
    // Kept for a leaves-the-battlefield trigger of this card, read back at this zone-change count.
    rules.departedAttachedTo = host;
    rules.departedAttachedToZoneChanges = getZoneChanges();
    rules.departedAttachedToHostZoneChanges = host ? host->getZoneChanges() : -1;
}

void Server_Card::setRemembered(const QList<Server_Card *> &cards, const QList<int> &players, bool known)
{
    rules.rememberedCards = records(cards);
    rules.rememberedPlayers = players;
    rules.rememberedKnown = known && !rules.rememberedMissed; // undoing an older write brings back no missed one
}

void Server_Card::rerecordImprintedCards(const QList<Server_Card *> &cards)
{
    for (RememberedObject &each : rules.imprintedCards) {
        if (each.recorded && cards.contains(qobject_cast<Server_Card *>(each.object.data()))) {
            each = recordObject(qobject_cast<Server_Card *>(each.object.data()));
        }
    }
}

void Server_Card::setDamage(int _damage)
{
    rules.damage = qBound(0, _damage, MAX_COUNTER_VALUE);
}

QString Server_Card::setAttribute(CardAttribute attribute, const QString &avalue, bool allCards)
{
    if (attribute == AttrTapped && avalue != "1" && allCards && doesntUntap) {
        return QVariant(tapped).toString();
    }

    return setAttribute(attribute, avalue);
}

QString Server_Card::setAttribute(CardAttribute attribute, const QString &avalue, Event_SetCardAttr *event)
{
    if (event) {
        event->set_attribute(attribute);
    }

    switch (attribute) {
        case AttrTapped: {
            setTapped(avalue == "1");
            break;
        }
        case AttrAttacking:
            setAttacking(avalue == "1");
            break;
        case AttrFaceDown:
            setFaceDown(avalue == "1");
            break;
        case AttrColor:
            setColor(avalue);
            break;
        case AttrPT:
            setPT(avalue);
            if (event) {
                event->set_attr_value(getPT().toStdString());
            }
            return getPT();
        case AttrAnnotation:
            setAnnotation(avalue);
            break;
        case AttrDoesntUntap:
            setDoesntUntap(avalue == "1");
            setDoesntUntapOnce(false); // a hand-made toggle, either way, is not the one-shot Pump mark
            break;
        case AttrDamage: {
            bool ok = false;
            const int parsed = avalue.toInt(&ok);
            setDamage(ok ? parsed : 0);
            if (event) {
                event->set_attr_value(QString::number(rules.damage).toStdString());
            }
            return QString::number(rules.damage);
        }
        case AttrSummoningSick:
            setSummoningSick(avalue == "1");
            break;
        case AttrHasHaste:
            setHasteReported(avalue == "1");
            break;
        case AttrPhasedOut:
            setPhasedOut(avalue == "1"); // the attached cards follow in Server_AbstractPlayer::setCardAttrHelper
            break;
        case AttrActiveFace:
            if (avalue.size() > MAX_NAME_LENGTH) {
                return QString(); // too long to be a face name; null means invalid
            }
            setActiveFace(avalue);
            break;
    }
    if (event) {
        event->set_attr_value(avalue.toStdString());
    }
    return avalue;
}

namespace
{
struct CanonicalCounter
{
    int id;
    const char *name;
};
constexpr CanonicalCounter CANONICAL_COUNTERS[] = {
    {100, "+1/+1"},
    {101, "-1/-1"},
    {102, "loyalty"},
    {103, "lore"},
    {104, "defense"},
    {105, "charge"},
    {106, "shield"},
    {107, "stun"},
    {108, "oil"},
    {109, "time"},
    {110, "finality"},
    // CR 122.1b keyword counters, spelled as Forge writes them, lowercased.
    {111, "flying"},
    {112, "first strike"},
    {113, "double strike"},
    {114, "deathtouch"},
    {115, "decayed"},
    {116, "exalted"},
    {117, "haste"},
    {118, "hexproof"},
    {119, "indestructible"},
    {120, "lifelink"},
    {121, "menace"},
    {122, "reach"},
    {123, "shadow"},
    {124, "trample"},
    {125, "vigilance"},
};
constexpr int MAX_COUNTER_TYPE_LENGTH = 64;
constexpr int MAX_DYNAMIC_COUNTER_TYPES = 50;

void fillEventType(Event_SetCardCounter *event, const QString &type)
{
    if (!type.isEmpty()) {
        event->set_counter_type(type.toStdString());
    }
}
} // namespace

QString Server_Card::normalizeCounterType(const QString &type)
{
    const QString lower = type.trimmed().toLower();
    static const QHash<QString, QString> aliases = {
        {"p1p1", "+1/+1"},
        {"m1m1", "-1/-1"},
        {"+1/+1 counter", "+1/+1"},
        {"-1/-1 counter", "-1/-1"},
    };
    return aliases.value(lower, lower);
}

int Server_Card::canonicalCounterId(const QString &normalizedType)
{
    for (const CanonicalCounter &c : CANONICAL_COUNTERS) {
        if (normalizedType == QLatin1String(c.name)) {
            return c.id;
        }
    }
    return -1;
}

QString Server_Card::canonicalCounterType(int id)
{
    for (const CanonicalCounter &c : CANONICAL_COUNTERS) {
        if (c.id == id) {
            return QString::fromLatin1(c.name);
        }
    }
    return {};
}

QString Server_Card::getCounterType(int id) const
{
    // Only counters registered by name count as named: an old client's plain id 100 stays unnamed.
    return counterTypes.value(id);
}

QMap<int, QString> Server_Card::getCounterTypes() const
{
    QMap<int, QString> result;
    for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
        const QString type = getCounterType(it.key());
        if (!type.isEmpty()) {
            result.insert(it.key(), type);
        }
    }
    return result;
}

int Server_Card::counterIdForType(const QString &type) const
{
    const QString name = normalizeCounterType(type);
    if (name.isEmpty() || name.size() > MAX_COUNTER_TYPE_LENGTH) {
        return -1;
    }
    if (const int canonical = canonicalCounterId(name); canonical >= 0) {
        return canonical;
    }
    int next = FIRST_DYNAMIC_COUNTER_ID;
    for (auto it = counterTypes.cbegin(); it != counterTypes.cend(); ++it) {
        if (it.value() == name) {
            return it.key();
        }
        next = qMax(next, it.key() + 1);
    }
    return next - FIRST_DYNAMIC_COUNTER_ID >= MAX_DYNAMIC_COUNTER_TYPES ? -1 : next;
}

void Server_Card::nameCanonicalCounter(int id)
{
    // A client that adds by canonical id (webatrice's "Add counter" menu sends 100 for +1/+1) never sends a
    // type. The id is already unambiguous, so name it; otherwise P/T and SBA ignore the counter.
    if (counterTypes.contains(id)) {
        return;
    }
    const QString type = canonicalCounterType(id);
    if (!type.isEmpty()) {
        counterTypes.insert(id, type);
    }
}

bool Server_Card::setCounterWithType(int id, const QString &type, int value, Event_SetCardCounter *event)
{
    if (!type.isEmpty() && value > 0 && (counters.contains(id) || counters.size() < MaxCounterKinds)) {
        counterTypes.insert(id, normalizeCounterType(type));
    }
    return setCounter(id, value, event);
}

bool Server_Card::setCounterByType(const QString &type, int value, Event_SetCardCounter *event)
{
    const int id = counterIdForType(type);
    if (id < 0) {
        return false;
    }
    return setCounterWithType(id, normalizeCounterType(type), value, event);
}

bool Server_Card::setCounter(int _id, int value, Event_SetCardCounter *event)
{
    // Clamp to valid card counter range [0, MAX_COUNTER_VALUE]
    value = qBound(0, value, MAX_COUNTER_VALUE);

    const int oldValue = counters.value(_id, 0);
    if (value == oldValue || (value && !counters.contains(_id) && counters.size() >= MaxCounterKinds)) {
        return false;
    }

    if (value) {
        counters.insert(_id, value);
        nameCanonicalCounter(_id);
    } else {
        counters.remove(_id);
        counterTypes.remove(_id);
    }

    if (event) {
        event->set_counter_id(_id);
        event->set_counter_value(value);
        fillEventType(event, getCounterType(_id));
    }

    return true;
}

bool Server_Card::incrementCounter(int counterId, int delta, Event_SetCardCounter *event)
{
    const int oldValue = counters.value(counterId, 0);
    // Clamp to [0, MAX_COUNTER_VALUE] for card counters
    const int newValue = addClamped(oldValue, delta, 0, MAX_COUNTER_VALUE);

    if (newValue == oldValue || (newValue && !counters.contains(counterId) && counters.size() >= MaxCounterKinds)) {
        return false;
    }

    if (newValue) {
        counters.insert(counterId, newValue);
        nameCanonicalCounter(counterId);
    } else {
        counters.remove(counterId);
        counterTypes.remove(counterId);
    }

    if (event) {
        event->set_counter_id(counterId);
        event->set_counter_value(newValue);
        fillEventType(event, getCounterType(counterId));
    }

    return true;
}

void Server_Card::setZone(Server_CardZone *_zone)
{
    if (zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer()) {
        lastTablePlayerId = zone->getPlayer()->getPlayerId();
    }
    zone = _zone;
    if (!zone) {
        return;
    }
    if (zone->getName() == ZoneNames::STACK && zone->getPlayer() && zone->getPlayer()->getGame()) {
        rules.stackStamp = zone->getPlayer()->getGame()->nextTimestamp();
    }
    if (zone->getName() == ZoneNames::TABLE) {
        const int playerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        if (rules.defaultControllerId < 0 && playerId >= 0) {
            rules.defaultControllerId = playerId;
        }
        if (lastTablePlayerId >= 0 && playerId >= 0 && lastTablePlayerId != playerId) {
            if (Server_Game *g = zone->getPlayer()->getGame();
                g && g->getAutomateCardEffects() && g->getGameStarted() && !g->isAutomatedControlChange()) {
                g->noteManualControlOverride(this, playerId);
            }
        }
        if (playerId >= 0) {
            lastTablePlayerId = playerId;
        }
    } else {
        rules.defaultControllerId = -1;
        lastTablePlayerId = -1;
    }
}

QString ownerNameIn(const QString &annotation)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    return ownerRegex.match(annotation).captured(1).trimmed();
}

// The owner note is added as the first line with a blank line after it; removing it drops that separator too.
QString annotationWithoutOwner(const QString &annotation)
{
    if (!annotation.contains(QLatin1String("Owner:"))) {
        return annotation;
    }
    static const QRegularExpression ownerLineRegex{QStringLiteral("^[ \\t]*Owner: ?[^\\n]*(?:\\n{1,2})?"),
                                                   QRegularExpression::MultilineOption};
    QString cleaned = annotation;
    cleaned.remove(ownerLineRegex);
    while (cleaned.startsWith(QLatin1Char('\n'))) {
        cleaned.remove(0, 1);
    }
    while (cleaned.endsWith(QLatin1Char('\n'))) {
        cleaned.chop(1);
    }
    return cleaned;
}

int annotationOwnerId(const Server_Game *game, const QString &annotation)
{
    const QString owner = ownerNameIn(annotation);
    if (!game || owner.isEmpty()) {
        return -1;
    }
    for (Server_AbstractPlayer *player : game->getPlayers()) {
        if (player->getUserInfo() && QString::compare(QString::fromStdString(player->getUserInfo()->name()).trimmed(),
                                                      owner, Qt::CaseInsensitive) == 0) {
            return player->getPlayerId();
        }
    }
    return -1;
}

QString annotationDisplayText(const Server_Card &card, const QString &annotation)
{
    QString text = annotationWithoutOwner(annotation);
    // The same condition refreshOfferGroupText writes the count under.
    if (card.isOfferedTrigger() && card.getOfferCount() > 1) {
        static const QRegularExpression countSuffix(QStringLiteral(" x\\d+$"));
        text.remove(countSuffix);
    }
    return text;
}

void setAnnotationFields(Event_SetCardAttr &event,
                         const Server_Game *game,
                         const Server_Card &card,
                         const QString &annotation)
{
    event.set_owner_player_id(annotationOwnerId(game, annotation));
    const QString text = annotationDisplayText(card, annotation);
    if (text != annotation) {
        event.set_annotation_text(text.toStdString());
    }
    if (card.isOfferedTrigger()) {
        event.set_offer_count(card.getOfferCount());
    }
}

void Server_Card::invalidateEvalCache() const
{
    if (zone && zone->getPlayer() && zone->getPlayer()->getGame()) {
        serverrules::invalidateActiveEvalCache(zone->getPlayer()->getGame());
    }
}

void Server_Card::setCopyOf(const QString &value)
{
    if (rules.copyOf == value) {
        return;
    }
    rules.copyOf = value;
    invalidateEvalCache();
}

void Server_Card::setCopyMods(const CardRulesState::CopyMods &mods)
{
    rules.copyMods = mods;
    invalidateEvalCache();
}

void Server_Card::setFaceDown(bool _facedown)
{
    if (facedown == _facedown) {
        return;
    }
    facedown = _facedown;
    rules.faceDownBy = FaceDownBy::Other; // whoever turned it face down says how, after this
    if (facedown) {
        rules.mayLookFaceDownPlayers.clear(); // A newly hidden card is shown to nobody yet
    }
    invalidateEvalCache();
    if (zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() && zone->getPlayer()->getGame()) {
        rules.timestamp = zone->getPlayer()->getGame()->nextTimestamp();
    }
}

void Server_Card::setActiveFace(const QString &_activeFace)
{
    if (rules.activeFace == _activeFace) {
        return;
    }
    rules.activeFace = _activeFace;
    invalidateEvalCache();
    if (!facedown && zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() && zone->getPlayer()->getGame()) {
        rules.timestamp = zone->getPlayer()->getGame()->nextTimestamp();
    }
}

void Server_Card::setParentCard(Server_Card *_parentCard)
{
    // Mode$ Unattached: this card leaves the permanent it was attached to (a moved host, a moved attachment or a
    // re-attach all pass here). Noted before the link is cleared, so the event still names the host.
    if (parentCard && parentCard != _parentCard && zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() &&
        zone->getPlayer()->getGame() && !zone->getPlayer()->getGame()->isGameClosed()) {
        // A closing game is tearing its zones down: the attachments it frees note no event for a game that is going.
        Server_Game *game = zone->getPlayer()->getGame();
        const rules::CardScriptLibrary *library =
            game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
        if (game->getAutomateCardEffects()) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::Unattached;
            event.subject = this;
            event.subjectZoneChanges = getZoneChanges();
            serverrules::applyPublicIdentity(event, this);
            event.controllerId = zone->getPlayer()->getPlayerId();
            event.attachedTo = parentCard;
            event.attachedToZoneChanges = parentCard->getZoneChanges();
            Server_CardZone *hostZone = parentCard->getZone();
            event.attachedToControllerId =
                hostZone && hostZone->getPlayer() ? hostZone->getPlayer()->getPlayerId() : -1;
            event.turnPlayerId = game->turn().getActivePlayer();
            if (library) {
                event.facts = serverrules::factsOf(*library, this, true);
                event.attachedToFacts = serverrules::factsOf(*library, parentCard, false);
            }
            game->noteTriggerEvent(event);
        }
    }
    const bool changed = parentCard != _parentCard;
    if (parentCard) {
        parentCard->removeAttachedCard(this);
    }
    parentCard = _parentCard;
    if (parentCard) {
        parentCard->addAttachedCard(this);
        hostLeftBattlefield = false;
    }
    if (changed) {
        invalidateEvalCache();
    }
}

bool Server_Card::isOfferedSourcePublic() const
{
    const Server_Card *source = getOfferedTriggerSource();
    if (!source || !source->getZone()) {
        return true;
    }
    if (!source->getFaceDown() && source->getZone()->getType() == ServerInfo_Zone::PublicZone) {
        return true;
    }
    // The object that made the ability: everyone saw it turn face down, or it was face down all along.
    return source->getZoneChanges() == rules.offeredSourceZoneChanges;
}

void Server_Card::getInfo(ServerInfo_Card *info, bool revealFaceDown, bool knowsAbilitySource)
{
    // A player allowed to look at the face-down card gets its face, as if it were turned up.
    const bool hidden = facedown && !revealFaceDown;
    QString displayedName = hidden ? QString() : cardRef.name;

    info->set_id(id);
    if (!hidden) {
        info->set_provider_id(cardRef.providerId.toStdString()); // the printing names the card as well as its name does
    }
    info->set_name(displayedName.toStdString());
    if (!hidden && !foil.isEmpty()) {
        info->set_foil(foil.toStdString());
    }
    info->set_x(coord_x);
    info->set_y(coord_y);
    if (hasFreePosition()) {
        info->set_free_x(freeX);
        info->set_free_y(freeY);
    }
    if (hidden) {
        info->set_face_down(true);
    }
    info->set_tapped(tapped);
    if (attacking) {
        info->set_attacking(true);
    }
    if (!color.isEmpty()) {
        info->set_color(color.toStdString());
    }
    if (!ptString.isEmpty()) {
        info->set_pt(ptString.toStdString());
    }
    if (!annotation.isEmpty()) {
        info->set_annotation(annotation.toStdString());
        const Server_Game *ownerGame = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
        if (const int ownerId = annotationOwnerId(ownerGame, annotation); ownerId >= 0) {
            info->set_owner_player_id(ownerId);
        }
        if (const QString text = annotationDisplayText(*this, annotation); text != annotation) {
            info->set_annotation_text(text.toStdString());
        }
    }
    if (isOfferedTrigger()) {
        info->set_ability_token(true);
        if (const Server_Card *source = getOfferedTriggerSource();
            source && (knowsAbilitySource || isOfferedSourcePublic())) {
            info->set_ability_source_id(source->getId());
        }
        if (offer().offeredAbility >= 0) {
            info->set_ability_index(offer().offeredAbility);
        }
        info->set_offer_count(getOfferCount());
    }
    if (destroyOnZoneChange) {
        info->set_destroy_on_zone_change(true);
    }
    if (doesntUntap) {
        info->set_doesnt_untap(true);
    }
    if (!hidden && !tokenScript.isEmpty()) {
        info->set_token_script(tokenScript.toStdString());
        if (!tokenTypes.isEmpty()) {
            info->set_types(tokenTypes.toStdString());
        }
    }
    if (zone && zone->getName() == ZoneNames::EXILE) {
        if (const auto link = exileby::linkOf(zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr, this)) {
            info->set_exiled_by_player_id(link->playerId);
            info->set_exiled_by_card_id(link->cardId);
            if (link->untilLeaves) {
                info->set_exiled_until_leaves(true);
            }
        }
    }
    rules.fillInfo(info, hidden, zone && zone->getName() == ZoneNames::TABLE);

    QMapIterator<int, int> cardCounterIterator(counters);
    while (cardCounterIterator.hasNext()) {
        cardCounterIterator.next();
        ServerInfo_CardCounter *counterInfo = info->add_counter_list();
        counterInfo->set_id(cardCounterIterator.key());
        counterInfo->set_value(cardCounterIterator.value());
        if (const QString type = getCounterType(cardCounterIterator.key()); !type.isEmpty()) {
            counterInfo->set_counter_type(type.toStdString());
        }
    }

    if (zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE) {
        if (Server_Game *game = zone->getPlayer()->getGame()) {
            const QString eot = game->buffs().eotSummaryOf(zone->getPlayer()->getPlayerId(), id);
            if (!eot.isEmpty()) {
                info->set_eot_buffs(eot.toStdString());
                game->buffs().eotSummaryInfoOf(zone->getPlayer()->getPlayerId(), id, *info->mutable_eot_summary());
            }
            if (!hidden && game->getAutomateCardEffects()) {
                for (const QString &goader : rules.attackGoadedBy) {
                    info->add_goaded_by(goader.toStdString());
                }
                for (const int goaderId : rules.attackGoadedByIds) {
                    info->add_goaded_by_player_ids(goaderId);
                }
                if (rules.attackMustAttack) {
                    info->set_must_attack(true);
                }
            }
            // Keywords the battlefield's statics grant this card, recomputed from the board for each snapshot.
            if (!hidden && game->getAutomateCardEffects() && game->getRoom() && game->getRoom()->getServer()) {
                if (const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary()) {
                    for (const QString &keyword : shownGrantedKeywords(game, *library, this)) {
                        info->add_granted_keywords(keyword.toStdString());
                    }
                    if (rules.manaReportedValid) {
                        rules.manaReported.fillProto(info->mutable_mana());
                    }
                    // Haste from the script, until-end-of-turn grants and statics (the combat keyword list).
                    const QStringList keywords = combatKeywordsOf(*library, this, nullptr);
                    for (const QString &keyword : keywords) {
                        if (keyword.compare(QStringLiteral("Haste"), Qt::CaseInsensitive) == 0) {
                            info->set_has_haste(true);
                            break;
                        }
                    }
                }
            }
        }
    }

    if (parentCard) {
        info->set_attach_player_id(parentCard->getZone()->getPlayer()->getPlayerId());
        info->set_attach_zone(parentCard->getZone()->getName().toStdString());
        info->set_attach_card_id(parentCard->getId());
    } else if (enchantedPlayerId >= 0) {
        // Attached to a player directly; attach_card_id stays at its default (-1) to tell this apart
        // from a card host.
        info->set_attach_player_id(enchantedPlayerId);
    }
}

void Server_Card::adoptSerial(quintptr oldSerial)
{
    if (oldSerial != 0) {
        serial = oldSerial;
    }
}

void Server_Card::removeLastSticker()
{
    if (!stickers.isEmpty()) {
        stickers.removeLast();
    }
}

void Server_Card::addMayLookFaceDown(int playerId)
{
    if (playerId >= 0) {
        rules.mayLookFaceDownPlayers.insert(playerId);
    }
}

void Server_Card::setSaddlerRecord(int epoch, const QList<int> &mountIds)
{
    rules.saddlerEpoch = epoch;
    rules.saddledMountIds = mountIds;
}

void Server_Card::setCastInfo(const QString &fromZone, int taxOwed)
{
    rules.castFromZone = fromZone;
    rules.castTaxOwed = taxOwed;
}

void Server_Card::setCastOption(const QString &key, bool exilesOnLeave, const QString &leaveReason)
{
    rules.castOption = key;
    rules.castOptionExilesOnLeave = exilesOnLeave;
    rules.castOptionLeaveReason = leaveReason;
}

void Server_Card::setCastModes(const QStringList &modes)
{
    rules.castModes = modes;
    rules.castModesChosen = true;
}

void Server_Card::setSplicedCardIds(const QList<int> &ids, const QStringList &names)
{
    rules.splicedCardIds = ids;
    rules.splicedCardNames = names;
    rules.spliceChosen = true;
}

void Server_Card::setCostRollResult(const QString &name, int value)
{
    rules.costRollName = value < 0 ? QString() : name;
    rules.costRollResult = value;
}

void Server_Card::setConvoked(int value, QList<RememberedObject> objects)
{
    rules.convoked = value;
    rules.convokedObjects = std::move(objects);
}

void Server_Card::recordLoyaltyAct(int epoch)
{
    rules.loyaltyPaidCount = rules.loyaltyPaidEpoch == epoch ? rules.loyaltyPaidCount + 1 : 1;
    rules.loyaltyPaidEpoch = epoch;
}

void Server_Card::unexhaust(const QString &key, int zoneChangesThen)
{
    if (zoneChangesThen == rules.zoneChanges) {
        rules.exhausted.remove(key);
    }
}

void Server_Card::exhaust(const QString &key, Server_Card *token)
{
    rules.exhausted.insert(key);
    token->rules.exhaustKey = key;
    token->rules.exhaustSourceZoneChanges = rules.zoneChanges;
}

void Server_Card::unexhaust(const Server_Card *token)
{
    if (!token->rules.exhaustKey.isEmpty() && token->rules.exhaustSourceZoneChanges == rules.zoneChanges) {
        rules.exhausted.remove(token->rules.exhaustKey);
    }
}

void Server_Card::setActivationCounted(bool value, int epoch)
{
    rules.activationCounted = value;
    rules.activationCountedEpoch = epoch;
}

void Server_Card::clearCastMode(CastMode mode)
{
    if (rules.castAs_.mode == mode) {
        rules.castAs_.mode = CastMode::Normal;
    }
}

void Server_Card::setPaidTapped(std::optional<QList<rules::CardFacts>> tapped, QList<RememberedObject> objects)
{
    rules.paidTapped = std::move(tapped);
    rules.paidTappedObjects = std::move(objects);
}

void Server_Card::setPaidCards(std::optional<QList<rules::CardFacts>> sacrificed,
                               std::optional<QList<rules::CardFacts>> discarded,
                               QList<RememberedObject> sacrificedObjects,
                               QList<RememberedObject> discardedObjects,
                               std::optional<QList<rules::CardFacts>> exiled,
                               QList<RememberedObject> exiledObjects)
{
    rules.paidSacrificed = std::move(sacrificed);
    rules.paidDiscarded = std::move(discarded);
    rules.paidExiled = std::move(exiled);
    rules.paidSacrificedObjects = std::move(sacrificedObjects);
    rules.paidDiscardedObjects = std::move(discardedObjects);
    rules.paidExiledObjects = std::move(exiledObjects);
}

void Server_Card::setKickerPaid(int kicks, bool buyback)
{
    rules.timesKicked = kicks;
    rules.buybackPaid = buyback;
}

void Server_Card::rememberPreviousCardId(int playerId, int cardId)
{
    if (playerId >= 0 && cardId >= 0) {
        previousCardIds.insert(playerId, cardId);
    }
}

void Server_Card::setCoords(int x, int y)
{
    coord_x = x;
    coord_y = y;
}

void Server_Card::setFreePosition(int x, int y)
{
    freeX = x;
    freeY = y;
}

void Server_Card::setManualPtDelta(int power, int toughness)
{
    manualPowerDelta = power;
    manualToughnessDelta = toughness;
}

void Server_Card::setChosenNumber(std::optional<int> value, bool secret)
{
    rules.chosenNumber = value;
    rules.chosenNumberSecret = secret;
}

void Server_Card::addChosenName(const QString &name)
{
    if (!name.isEmpty() && !rules.chosenNames.contains(name)) {
        rules.chosenNames.append(name);
    }
}

void Server_Card::markRememberedMissed()
{
    rules.rememberedMissed = true;
    rules.rememberedKnown = false;
}

void Server_Card::setSpawnerEvent(const TriggerEventRecord &event)
{
    offerMut().spawnerEvent = event;
    offerMut().spawnerEventSet = true;
}

void Server_Card::setAttackRequirementMarker(const QStringList &goadedBy,
                                             const QList<int> &goadedByIds,
                                             bool mustAttack)
{
    rules.attackGoadedBy = goadedBy;
    rules.attackGoadedByIds = goadedByIds;
    rules.attackMustAttack = mustAttack;
}

void Server_Card::setPhasedOut(bool out, bool indirectly)
{
    rules.phasedOut = out;
    rules.phasedOutIndirectly = out && indirectly;
    rules.phasedOutHeld = out && rules.phasedOutHeld;
}

Server_Card *Server_Card::takeStashedCard()
{
    Server_Card *oldStashedCard = stashedCard;
    stashedCard = nullptr;
    return oldStashedCard;
}

QList<Server_Card *> TriggerEventRecord::batchPtrs() const
{
    QList<Server_Card *> result;
    for (int i = 0; i < batch.size(); ++i) {
        auto *seen = static_cast<Server_Card *>(batch[i].data());
        const int zoneChanges = i < batchZoneChanges.size() ? batchZoneChanges[i] : -1;
        if (!seen || zoneChanges < 0 || seen->getZoneChanges() != zoneChanges) {
            return {};
        }
        result.append(seen);
    }
    return result;
}

QList<Server_Card *> TriggerEventRecord::sameObjects(const QList<QPointer<Server_ArrowTarget>> &objects,
                                                     const QList<int> &zoneChanges)
{
    QList<Server_Card *> result;
    for (int i = 0; i < objects.size(); ++i) {
        auto *seen = static_cast<Server_Card *>(objects[i].data());
        const int changes = i < zoneChanges.size() ? zoneChanges[i] : -1;
        if (!seen || changes < 0 || seen->getZoneChanges() != changes) {
            return {};
        }
        result.append(seen);
    }
    return result;
}

QList<Server_Card *> TriggerEventRecord::remainingEventSources() const
{
    QList<Server_Card *> result;
    for (int i = 0; i < eventSources.size(); ++i) {
        result += sameObjects({eventSources[i]}, {eventSourceZoneChanges.value(i, -1)});
    }
    return result;
}
