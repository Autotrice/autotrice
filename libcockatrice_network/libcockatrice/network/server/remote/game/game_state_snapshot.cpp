#include "game_state_snapshot.h"

#include "game_state_rules.h"
#include "game_state_same.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_trigger_event.h"

#include <QDebug>
#include <algorithm>
#include <libcockatrice/utility/zone_names.h>
#include <limits>

// ---- Server_Card: whole-card capture and restore ---------------------------------------------------------------

namespace
{
template <typename T> void captureField(T &to, const T &from)
{
    to = from;
}
void captureField(std::optional<CardOfferState> &to, const std::unique_ptr<CardOfferState> &from)
{
    to = from ? std::optional(*from) : std::nullopt;
}
template <typename T> void restoreField(T &to, const T &from)
{
    to = from;
}
void restoreField(std::unique_ptr<CardOfferState> &to, const std::optional<CardOfferState> &from)
{
    to = from ? std::make_unique<CardOfferState>(*from) : nullptr;
}
} // namespace

Server_CardState Server_Card::captureAll() const
{
    Server_CardState state;
#define SERVER_CARD_STATE_CAPTURE(type, name) captureField(state.name, name);
    SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_CAPTURE)
#undef SERVER_CARD_STATE_CAPTURE
    return state;
}

void Server_Card::restoreAll(const Server_CardState &state){
#define SERVER_CARD_STATE_RESTORE(type, name) restoreField(name, state.name);
    SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_RESTORE)
#undef SERVER_CARD_STATE_RESTORE
}

// ---- Server_Game ------------------------------------------------------------------------------------------------

SnapshotRegistry &Server_Game::snapshotRegistry()
{
    if (!snapshotRegistryPtr) {
        snapshotRegistryPtr = new SnapshotRegistry(this);
    }
    return *snapshotRegistryPtr;
}

namespace gamestate
{

// ---- comparisons -------------------------------------------------------------------------------------------------

inline bool same(const color &a, const color &b)
{
    return a.SerializeAsString() == b.SerializeAsString();
}

inline bool same(const AbilityTokenMark &a, const AbilityTokenMark &b)
{
    return a.source == b.source && a.abilityIndex == b.abilityIndex && a.triggerIndex == b.triggerIndex &&
           a.originalHost == b.originalHost && a.sourceZoneChanges == b.sourceZoneChanges &&
           a.sourceSerial == b.sourceSerial;
}

bool sameCard(const Server_CardState &a, const Server_CardState &b)
{
    return true
#define SERVER_CARD_STATE_SAME(type, name) &&same(a.name, b.name)
        SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_SAME)
#undef SERVER_CARD_STATE_SAME
            ;
}

bool CardZoneState::operator==(const CardZoneState &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[cards_, coordinateMap_, freePilesMap_, freeSpaceMap_, cardsBeingLookedAt_,
                                  playersWithWritePermission_, alwaysRevealTopCard_, alwaysLookAtTopCard_,
                                  staticRevealTopCard_, staticLookAtTopCard_] = *this;
    return same(cards, other.cards) && same(coordinateMap, other.coordinateMap) &&
           same(freePilesMap, other.freePilesMap) && same(freeSpaceMap, other.freeSpaceMap) &&
           cardsBeingLookedAt == other.cardsBeingLookedAt &&
           playersWithWritePermission == other.playersWithWritePermission &&
           alwaysRevealTopCard == other.alwaysRevealTopCard && alwaysLookAtTopCard == other.alwaysLookAtTopCard &&
           staticRevealTopCard == other.staticRevealTopCard && staticLookAtTopCard == other.staticLookAtTopCard;
}

bool ArrowValue::operator==(const ArrowValue &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    // targetCard is targetItem when that is a card (captureArrows), so it is not compared on its own.
    [[maybe_unused]] const auto &[id_, startCard_, targetItem_, targetCard_, arrowColor_, phaseCreated_, phaseDeleted_,
                                  legality_, legalLinks_] = *this;
    return id == other.id && startCard == other.startCard && targetItem == other.targetItem &&
           same(arrowColor, other.arrowColor) && phaseCreated == other.phaseCreated &&
           phaseDeleted == other.phaseDeleted && legality == other.legality && legalLinks == other.legalLinks;
}

bool CounterValue::operator==(const CounterValue &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[id_, name_, counterColor_, radius_, count_] = *this;
    return id == other.id && name == other.name && same(counterColor, other.counterColor) && radius == other.radius &&
           count == other.count;
}

bool AbstractPlayerScalars::operator==(const AbstractPlayerScalars &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[nextCardId_, nextTokenMark_, nextTokenId_, releasedTokenIds_, freeformBattlefield_,
                                  crossOwnerMoves_, restoringSpell_, borrowedCasts_] = *this;
    return nextCardId == other.nextCardId && same(nextTokenMark, other.nextTokenMark) &&
           nextTokenId == other.nextTokenId && releasedTokenIds == other.releasedTokenIds &&
           freeformBattlefield == other.freeformBattlefield && crossOwnerMoves == other.crossOwnerMoves &&
           restoringSpell == other.restoringSpell && same(borrowedCasts, other.borrowedCasts);
}

bool PlayerScalars::operator==(const PlayerScalars &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[lastDrawList_, commanders_, commanderTaxCounters_, commanderDamageCounters_,
                                  detachedCommanderDamage_, poisonCounterId_, completedDungeons_, speedCounterId_,
                                  speedRaisedTurn_, speedRaisedTo_, madnessQueue_, madnessHold_, miracleCasts_] = *this;
    return lastDrawList == other.lastDrawList && same(commanders, other.commanders) &&
           same(commanderTaxCounters, other.commanderTaxCounters) &&
           same(commanderDamageCounters, other.commanderDamageCounters) &&
           same(detachedCommanderDamage, other.detachedCommanderDamage) && poisonCounterId == other.poisonCounterId &&
           completedDungeons == other.completedDungeons && speedCounterId == other.speedCounterId &&
           speedRaisedTurn == other.speedRaisedTurn && speedRaisedTo == other.speedRaisedTo &&
           madnessQueue == other.madnessQueue && madnessHold == other.madnessHold &&
           same(miracleCasts, other.miracleCasts);
}

bool ManaState::operator==(const ManaState &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[history_, actionsRecorded_, restricted_, persistent_, combat_, companionActionUsed_] =
        *this;
    // Records are edited in place after they are pushed, by a later command (markRiderAsked, clearTappedNote), so the
    // length alone misses those edits: compare the records too. A history still shared with the other one (the common
    // case: nothing wrote to it since the capture) is equal without a look.
    return actionsRecorded == other.actionsRecorded && history.size() == other.history.size() &&
           same(restricted, other.restricted) && persistent == other.persistent && combat == other.combat &&
           companionActionUsed == other.companionActionUsed &&
           (history.isSharedWith(other.history) || rsame(history, other.history));
}

// ---- Access: reading and writing private state --------------------------------------------------------------------

CardZoneState Access::captureZone(const Server_CardZone &zone)
{
    CardZoneState state;
    state.cards = zone.cards;
    state.coordinateMap = zone.coordinateMap;
    state.freePilesMap = zone.freePilesMap;
    state.freeSpaceMap = zone.freeSpaceMap;
    state.cardsBeingLookedAt = zone.cardsBeingLookedAt;
    state.playersWithWritePermission = zone.playersWithWritePermission;
    state.alwaysRevealTopCard = zone.alwaysRevealTopCard;
    state.alwaysLookAtTopCard = zone.alwaysLookAtTopCard;
    state.staticRevealTopCard = zone.staticRevealTopCard;
    state.staticLookAtTopCard = zone.staticLookAtTopCard;
    return state;
}

void Access::restoreZone(Server_CardZone &zone, const CardZoneState &state)
{
    zone.cards = state.cards;
    zone.coordinateMap = state.coordinateMap;
    zone.freePilesMap = state.freePilesMap;
    zone.freeSpaceMap = state.freeSpaceMap;
    zone.cardsBeingLookedAt = state.cardsBeingLookedAt;
    zone.playersWithWritePermission = state.playersWithWritePermission;
    zone.alwaysRevealTopCard = state.alwaysRevealTopCard;
    zone.alwaysLookAtTopCard = state.alwaysLookAtTopCard;
    zone.staticRevealTopCard = state.staticRevealTopCard;
    zone.staticLookAtTopCard = state.staticLookAtTopCard;
}

void Access::setZoneCards(Server_CardZone &zone, const QList<Server_Card *> &cards)
{
    zone.cards = cards;
}

void Access::placeKeptGridCard(Server_CardZone &zone, Server_Card *card)
{
    if (!zone.has_coords || !card || card->getParentCard()) {
        return;
    }
    int x = card->getX();
    int y = card->getY();
    if (y < 0) {
        y = 0;
    }
    const QMap<int, Server_Card *> &row = zone.coordinateMap.value(y);
    if (x < 0 || row.contains(x)) {
        // Pass -1 so getFreeGridColumn allocates an empty pile rather than stacking onto x + 1 / x + 2.
        x = zone.getFreeGridColumn(-1, y, card->getName(), true);
        if (x < 0 || row.contains(x) || row.contains(x + 1) || row.contains(x + 2)) {
            x = 0;
            while (row.contains(x) || row.contains(x + 1) || row.contains(x + 2)) {
                x += 3;
            }
        }
    }
    card->setCoords(x, y);
    zone.insertCardIntoCoordMap(card, x, y);
}

void Access::removeFromCoordMap(Server_CardZone &zone, Server_Card *card, int oldX, int oldY)
{
    zone.removeCardFromCoordMap(card, oldX, oldY);
}

/// Whether @p target is a player of @p game, found by address alone: a saved target may be deleted by now.
static bool isPlayer(const Server_Game *game, const Server_ArrowTarget *target)
{
    const QMap<int, Server_AbstractPlayer *> all = game->getPlayers();
    return std::any_of(all.cbegin(), all.cend(), [target](const Server_AbstractPlayer *player) {
        return static_cast<const Server_ArrowTarget *>(player) == target;
    });
}

PlayerState Access::capturePlayer(const Server_AbstractPlayer &player)
{
    PlayerState state;
    state.ap.nextCardId = player.nextCardId;
    state.ap.nextTokenMark = player.nextTokenMark;
    state.ap.nextTokenId = player.nextTokenId;
    state.ap.releasedTokenIds = player.releasedTokenIds;
    state.ap.freeformBattlefield = player.freeformBattlefield;
    state.ap.crossOwnerMoves = player.crossOwnerMoves;
    state.ap.restoringSpell = player.restoringSpell;
    state.ap.borrowedCasts = player.borrowedCasts;
    for (const Server_Arrow *arrow : player.arrows) {
        ArrowValue value;
        value.id = arrow->getId();
        value.startCard = arrow->getStartCard();
        value.targetItem = arrow->getTargetItem();
        if (!isPlayer(player.getGame(), value.targetItem)) {
            value.targetCard = static_cast<Server_Card *>(value.targetItem);
        }
        value.arrowColor = arrow->getColor();
        value.phaseCreated = arrow->getPhaseCreated();
        value.phaseDeleted = arrow->getPhaseDeleted();
        value.legality = arrow->getDrawnLegality();
        value.legalLinks = arrow->getDrawnLegalLinks();
        state.arrows.append(value);
    }
    if (const auto *p = qobject_cast<const Server_Player *>(&player)) {
        state.isPlayer = true;
        state.ps.lastDrawList = p->lastDrawList;
        state.ps.commanders = p->commanders;
        state.ps.commanderTaxCounters = p->commanderTaxCounters;
        state.ps.commanderDamageCounters = p->commanderDamageCounters;
        state.ps.detachedCommanderDamage = p->detachedCommanderDamage;
        state.ps.poisonCounterId = p->poisonCounterId;
        state.ps.completedDungeons = p->completedDungeons;
        state.ps.speedCounterId = p->speedCounterId;
        state.ps.speedRaisedTurn = p->speedRaisedTurn;
        state.ps.speedRaisedTo = p->speedRaisedTo;
        state.ps.madnessQueue = p->madnessQueue;
        state.ps.madnessHold = p->madnessHold;
        state.ps.miracleCasts = p->miracleCasts;
        for (const Server_Counter *counter : p->counters) {
            state.counters.append(
                {counter->getId(), counter->getName(), counter->getColor(), counter->getRadius(), counter->getCount()});
        }
        state.mana.history = p->manaHistory;
        state.mana.actionsRecorded = p->manaActionsRecorded;
        state.mana.restricted = p->restrictedLots;
        state.mana.persistent = p->persistentMana;
        state.mana.combat = p->combatMana;
        state.mana.companionActionUsed = p->companionActionUsed;
    }
    return state;
}

void Access::restoreScalars(Server_AbstractPlayer &player, const AbstractPlayerScalars &state)
{
    player.nextCardId = state.nextCardId;
    player.nextTokenMark = state.nextTokenMark;
    player.nextTokenId = state.nextTokenId;
    player.releasedTokenIds = state.releasedTokenIds;
    player.freeformBattlefield = state.freeformBattlefield;
    player.crossOwnerMoves = state.crossOwnerMoves;
    player.restoringSpell = state.restoringSpell;
    player.borrowedCasts = state.borrowedCasts;
}

void Access::restoreArrows(Server_AbstractPlayer &player, const QList<ArrowValue> &arrows)
{
    qDeleteAll(player.arrows);
    player.arrows.clear();
    for (const ArrowValue &value : arrows) {
        auto *arrow = new Server_Arrow(value.id, value.startCard, value.targetItem, value.arrowColor,
                                       value.phaseCreated, value.phaseDeleted);
        arrow->setDrawnLegality(value.legality);
        arrow->setDrawnLegalLinks(value.legalLinks);
        player.arrows.insert(value.id, arrow);
    }
}

void Access::dropArrowsOf(Server_AbstractPlayer &player, const QList<Server_Card *> &cards)
{
    for (auto it = player.arrows.begin(); it != player.arrows.end();) {
        const Server_Arrow *arrow = it.value();
        const bool ends = std::any_of(cards.cbegin(), cards.cend(), [arrow](const Server_Card *card) {
            return arrow->getStartCard() == card || arrow->getTargetItem() == card;
        });
        if (ends) {
            delete arrow;
            it = player.arrows.erase(it);
        } else {
            ++it;
        }
    }
}

void Access::restoreScalars(Server_Player &p, const PlayerScalars &state)
{
    p.lastDrawList = state.lastDrawList;
    p.commanders = state.commanders;
    p.commanderTaxCounters = state.commanderTaxCounters;
    p.commanderDamageCounters = state.commanderDamageCounters;
    p.detachedCommanderDamage = state.detachedCommanderDamage;
    p.poisonCounterId = state.poisonCounterId;
    p.completedDungeons = state.completedDungeons;
    p.speedCounterId = state.speedCounterId;
    p.speedRaisedTurn = state.speedRaisedTurn;
    p.speedRaisedTo = state.speedRaisedTo;
    p.madnessQueue = state.madnessQueue;
    p.madnessHold = state.madnessHold;
    p.miracleCasts = state.miracleCasts;
}

/// The count to put back: moved by what the entry changed (PlayerDelta::countersAfter).
static int countBefore(const Server_Player &p, const PlayerDelta &delta, const CounterValue &value, int now)
{
    if (!delta.countersAfter || !delta.countersAfter->contains(value.id)) {
        return value.count;
    }
    const qint64 count = qint64(now) + value.count - delta.countersAfter->value(value.id);
    // Mana that was added by hand can be spent already; life can go below 0.
    const int least = p.manaTypeForCounter(value.id) >= 0 ? 0 : std::numeric_limits<int>::min();
    return int(qBound(qint64(least), count, qint64(std::numeric_limits<int>::max())));
}

void Access::restoreCounters(Server_Player &p, const PlayerDelta &delta)
{
    QSet<int> kept;
    for (const CounterValue &value : *delta.counters) {
        kept.insert(value.id);
        Server_Counter *existing = p.counters.value(value.id, nullptr);
        // An id does not name a counter: newCounterId is max+1, so a deleted counter's id is handed to the next
        // created one (cmdDelCounter). Keep the object only while its type matches, or the restored state would
        // carry the wrong counter type (name, colour, radius) under the right id.
        if (existing && existing->getName() == value.name && same(existing->getColor(), value.counterColor) &&
            existing->getRadius() == value.radius) {
            (void)existing->setCount(countBefore(p, delta, value, existing->getCount()));
        } else {
            delete existing;
            p.counters.insert(value.id,
                              new Server_Counter(value.id, value.name, value.counterColor, value.radius, value.count));
        }
    }
    for (auto it = p.counters.begin(); it != p.counters.end();) {
        if (kept.contains(it.key()) || (delta.countersAfter && !delta.countersAfter->contains(it.key()))) {
            ++it;
        } else {
            delete it.value();
            it = p.counters.erase(it);
        }
    }
}

namespace
{
QList<rules::ManaLot> lotsOnlyIn(const QList<rules::ManaLot> &from, const QList<rules::ManaLot> &subtract)
{
    QList<rules::ManaLot> rest = from;
    for (const rules::ManaLot &lot : subtract) {
        int need = lot.count;
        for (rules::ManaLot &have : rest) {
            if (need > 0 && have.sameKind(lot)) {
                const int cut = qMin(need, have.count);
                have.count -= cut;
                need -= cut;
            }
        }
    }
    rest.removeIf([](const rules::ManaLot &lot) { return lot.count <= 0; });
    return rest;
}

QList<rules::ProvenanceLot> provenanceOnlyIn(const QList<rules::ProvenanceLot> &from,
                                             const QList<rules::ProvenanceLot> &subtract)
{
    QList<rules::ProvenanceLot> rest = from;
    for (const rules::ProvenanceLot &lot : subtract) {
        int need = lot.count;
        for (rules::ProvenanceLot &have : rest) {
            if (need > 0 && have.sameKind(lot)) {
                const int cut = qMin(need, have.count);
                have.count -= cut;
                need -= cut;
            }
        }
    }
    rest.removeIf([](const rules::ProvenanceLot &lot) { return lot.count <= 0; });
    return rest;
}

ManaState mergeManaState(const ManaState &before, const ManaState &after, const ManaState &live)
{
    ManaState target = before;
    bool hasNewer = false;
    for (const ManaRecord &record : live.history) {
        if (record.serial > after.actionsRecorded) {
            target.history.append(record); // a mana action taken after the record
            hasNewer = true;
        }
    }
    target.actionsRecorded = before.actionsRecorded + (live.actionsRecorded - after.actionsRecorded);
    if (hasNewer) {
        // Never reuse a serial still held by a kept ManaRecord.
        target.actionsRecorded = std::max(target.actionsRecorded, live.actionsRecorded);
    }
    for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
        target.persistent.at(i) = qMax(0, live.persistent.at(i) + before.persistent.at(i) - after.persistent.at(i));
        target.combat.at(i) =
            qBound(0, live.combat.at(i) + before.combat.at(i) - after.combat.at(i), target.persistent.at(i));
    }
    target.restricted = before.restricted;
    for (const rules::ManaLot &lot : lotsOnlyIn(live.restricted.lots(), after.restricted.lots())) {
        target.restricted.add(lot);
    }
    const QList<rules::ManaLot> spentLots = lotsOnlyIn(after.restricted.lots(), live.restricted.lots());
    if (!spentLots.isEmpty()) {
        (void)target.restricted.remove(spentLots);
    }
    for (const rules::ProvenanceLot &lot :
         provenanceOnlyIn(live.restricted.provenance(), after.restricted.provenance())) {
        target.restricted.addProvenance(lot);
    }
    const QList<rules::ProvenanceLot> spentProvenance =
        provenanceOnlyIn(after.restricted.provenance(), live.restricted.provenance());
    if (!spentProvenance.isEmpty()) {
        target.restricted.removeProvenance(spentProvenance);
    }
    if (live.companionActionUsed != after.companionActionUsed) {
        target.companionActionUsed = live.companionActionUsed;
    }
    return target;
}

/// If @p record references a card moved by the entry, returns a display name for that card; otherwise empty.
QString movedCardNamedByManaRecord(const ManaRecord &record,
                                   int payerId,
                                   const QHash<int, QSet<int>> &movedCardIds,
                                   const QHash<int, QSet<int>> &movedOntoStack)
{
    const auto fallbackName = [&record](const QString &name) {
        if (!name.isEmpty()) {
            return name;
        }
        return record.cardName.isEmpty() ? QStringLiteral("a card") : record.cardName;
    };
    const auto isMoved = [&movedCardIds](int playerId, int cardId) {
        return cardId >= 0 && movedCardIds.value(playerId).contains(cardId);
    };
    if (record.kind == ManaRecord::PayCost && movedOntoStack.value(payerId).contains(record.cardId)) {
        // The payment for the spell this entry put on the stack is the payment undoEntryWithPayments
        // handles; a stuck one is deliberately left behind instead of blocking the cast's undo.
        return {};
    }
    if (isMoved(payerId, record.cardId)) {
        return fallbackName(record.cardName);
    }
    for (int i = 0; i < record.tappedIds.size(); ++i) {
        if (isMoved(payerId, record.tappedIds.at(i))) {
            return fallbackName(record.tappedNames.value(i));
        }
    }
    for (const ManaRecord::UntappedPick &pick : record.untappedPicks) {
        if (isMoved(pick.playerId, pick.cardId)) {
            return fallbackName(pick.name);
        }
    }
    if (isMoved(payerId, record.sacrificedCardId)) {
        return fallbackName(record.cardName);
    }
    for (int id : record.sacrificedCardIds) {
        if (isMoved(payerId, id)) {
            return fallbackName(record.cardName);
        }
    }
    for (const ManaRecord::AltExiled &exiled : record.altExiled) {
        if (isMoved(payerId, exiled.cardId)) {
            return fallbackName(exiled.name);
        }
    }
    for (const ResolveUndoStep &step : record.altLeft) {
        for (const ResolveSnapshotCard &card : step.leftBattlefield) {
            if (isMoved(card.playerId, card.cardId) || isMoved(card.ownerId, card.movedCardId)) {
                return fallbackName(card.name);
            }
        }
    }
    for (const ManaRecord::UnattachedForCost &unattached : record.unattachedForCost) {
        if (isMoved(unattached.attachedPlayerId, unattached.attachedCardId) ||
            isMoved(unattached.hostPlayerId, unattached.hostCardId)) {
            return fallbackName(record.cardName);
        }
    }
    if (record.loyaltyRecorded && isMoved(payerId, record.loyaltySourceId)) {
        return fallbackName(record.loyaltySourceName);
    }
    if (record.counterAllRecorded && isMoved(payerId, record.counterAllSourceId)) {
        return fallbackName(record.cardName);
    }
    if (isMoved(payerId, record.selfCostSourceId)) {
        return fallbackName(record.cardName);
    }
    if (record.ninjaRecorded && isMoved(payerId, record.ninjaCardId)) {
        return fallbackName(record.cardName);
    }
    return {};
}
} // namespace

void Access::restoreMana(Server_Player &p, const ManaState &state, const ManaState *afterState)
{
    if (!afterState) {
        p.manaHistory = state.history;
        p.manaActionsRecorded = state.actionsRecorded;
        p.restrictedLots = state.restricted;
        p.persistentMana = state.persistent;
        p.combatMana = state.combat;
        p.companionActionUsed = state.companionActionUsed;
        return;
    }
    ManaState live;
    live.history = p.manaHistory;
    live.actionsRecorded = p.manaActionsRecorded;
    live.restricted = p.restrictedLots;
    live.persistent = p.persistentMana;
    live.combat = p.combatMana;
    live.companionActionUsed = p.companionActionUsed;
    const ManaState target = mergeManaState(state, *afterState, live);
    p.manaHistory = target.history;
    p.manaActionsRecorded = target.actionsRecorded;
    p.restrictedLots = target.restricted;
    p.persistentMana = target.persistent;
    p.combatMana = target.combat;
    p.companionActionUsed = target.companionActionUsed;
}

QList<ManaRecord> Access::newerManaAfter(const Server_Player &player, int serial)
{
    QList<ManaRecord> out;
    for (const ManaRecord &record : player.manaHistory) {
        if (record.serial > serial) {
            out.append(record);
        }
    }
    return out;
}

Server_Card *Access::stashOf(const Server_Card *card)
{
    return card->stashedCard;
}

void Access::unlink(Server_Card *card, bool neighboursLive)
{
    if (neighboursLive) {
        for (Server_Card *attached : card->attachedCards) {
            attached->parentCard = nullptr;
        }
        if (card->parentCard) {
            card->parentCard->attachedCards.removeAll(card);
        }
    }
    card->attachedCards.clear();
    card->parentCard = nullptr;
    card->zone = nullptr;
}

// ---- capture ------------------------------------------------------------------------------------------------------

namespace
{

void addCard(GameStateSnapshot &snapshot, Server_Card *card)
{
    if (!card || snapshot.cards.contains(card)) {
        return;
    }
    const Server_CardState state = card->captureAll();
    snapshot.cards.insert(card, state);
    addCard(snapshot, state.stashedCard);
    for (Server_Card *merged : state.mergedCards) {
        addCard(snapshot, merged);
    }
}

/// The cards that exist in the game's zones now, with the cards stashed behind or merged into them.
QSet<Server_Card *> liveCards(const Server_Game *game)
{
    QSet<Server_Card *> live;
    for (const Server_AbstractPlayer *player : game->getPlayers()) {
        for (const Server_CardZone *zone : player->getZones()) {
            for (Server_Card *card : zone->getCards()) {
                QList<Server_Card *> pending{card};
                while (!pending.isEmpty()) {
                    Server_Card *c = pending.takeLast();
                    if (c && !live.contains(c)) {
                        live.insert(c);
                        pending.append(Access::stashOf(c));
                        pending.append(c->getMergedCards());
                    }
                }
            }
        }
    }
    return live;
}

PlayerDelta wholePlayer(const PlayerState &state)
{
    PlayerDelta delta;
    delta.ap = state.ap;
    delta.arrows = state.arrows;
    if (state.isPlayer) {
        delta.ps = state.ps;
        delta.counters = state.counters;
        delta.mana = state.mana;
    }
    return delta;
}

/// Finds the cards the before-values name whose object is gone: a token the game destroyed comes back with an undo as a
/// new object under its old id. Only a parked card can be read, so whoever holds the before-values holds every card
/// they name (GameStateDelta::referencedCards).
class CardsMadeAgain
{
public:
    CardsMadeAgain(Server_Game *_game, const QSet<Server_Card *> &_live, const QList<Server_Card *> &_leaving)
        : game(_game), live(_live), leaving(_leaving)
    {
    }
    /// @p card itself while it is in play, else the token made again for it: a token made again by undo takes over
    /// the old object's serial, wherever it is now (it may have changed controller, player or id). Null when there is
    /// neither.
    Server_Card *current(Server_Card *card, const Server_CardZone *) const
    {
        if (live.contains(card)) {
            return card;
        }
        if (!game->snapshotRegistry().isParked(card) || !card->getDestroyOnZoneChange()) {
            return nullptr;
        }
        for (Server_Card *other : live) {
            if (other->getDestroyOnZoneChange() && other->getSerial() == card->getSerial() &&
                !leaving.contains(other)) {
                return other;
            }
        }
        return nullptr;
    }

private:
    Server_Game *game;
    const QSet<Server_Card *> &live;
    const QList<Server_Card *> &leaving; ///< cards the undo takes away, never the ones it looks for
};

/// The zones as they are now, and which of them are about to be restored.
///
/// A mana action makes no entry, so cards can have moved since the newest entry was made. Writing its values then would
/// leave a card in two zones or in none, or attached on one side only. Such a card is deleted twice or never, or hangs
/// its destructor. So an entry is undone only while every card it names is where it left it.
class Places
{
public:
    Places(const QMap<int, Server_AbstractPlayer *> &_all, const QMap<ZoneKey, CardZoneState> &zones) : all(_all)
    {
        for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
            for (const Server_CardZone *zone : it.value()->getZones()) {
                if (zones.contains({it.key(), zone->getName()})) {
                    restored.insert(zone);
                }
                for (Server_Card *card : zone->getCards()) {
                    now.insert(card, zone);
                }
            }
        }
    }
    /// Null for a card in no zone: one that is parked, or stashed behind or merged into another.
    const Server_CardZone *zoneOf(Server_Card *card) const
    {
        return now.value(card, nullptr);
    }
    const Server_CardZone *zoneAt(const ZoneKey &key) const
    {
        const Server_AbstractPlayer *player = all.value(key.first, nullptr);
        return player ? player->getZones().value(key.second, nullptr) : nullptr;
    }
    bool restoredContains(const Server_CardZone *zone) const
    {
        return restored.contains(zone);
    }
    /// The activated-ability tokens on a restored stack that nothing accounts for and no payment still backs: a paid
    /// activation makes no entry, so an older entry doesn't know of its token, and once its payment was taken back
    /// undoing that older entry takes the unpaid token away. Newer paid abilities, spells and trigger offers stay.
    QList<Server_Card *> unknownOnStack(const QHash<Server_Card *, Server_CardState> &cards,
                                        const QMap<ZoneKey, CardZoneState> &zones,
                                        const QList<Server_Card *> &toRetire) const
    {
        QList<Server_Card *> unknown;
        for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
            const Server_CardZone *zone = zoneAt(it.key());
            if (!zone || zone->getName() != ZoneNames::STACK) {
                continue;
            }
            const auto *holder = qobject_cast<const Server_Player *>(zone->getPlayer());
            for (Server_Card *card : zone->getCards()) {
                if (!card->getDestroyOnZoneChange() || !card->isOfferedAbility() || it.value().cards.contains(card) ||
                    cards.contains(card) || toRetire.contains(card)) {
                    continue;
                }
                if (holder && holder->isPaidFor(card)) {
                    continue;
                }
                unknown.append(card);
            }
        }
        return unknown;
    }
    /// Whether every card that is in a restored zone, or will be, is accounted for. @p zones already names the cards
    /// that are there now.
    bool zonesAddUp(const QHash<Server_Card *, Server_CardState> &cards,
                    const QMap<ZoneKey, CardZoneState> &zones,
                    const QList<Server_Card *> &toRetire) const
    {
        QSet<Server_Card *> listed;
        for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
            for (Server_Card *card : it.value().cards) {
                if (!cards.contains(card) && zoneOf(card) != zoneAt(it.key())) {
                    qWarning() << "writeBack: a card that was in zone" << it.key().second << "has moved since";
                    return false;
                }
                listed.insert(card);
            }
        }
        for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
            const bool inRestored = restored.contains(it.value());
            if (toRetire.contains(it.key())) {
                if (!inRestored) {
                    qWarning() << "writeBack: a card to take away is in a zone that is not restored";
                    return false;
                }
            } else if (inRestored && !listed.contains(it.key()) && !cards.contains(it.key())) {
                qWarning() << "writeBack: a card came to zone" << it.value()->getName() << "since";
                return false;
            }
        }
        return true;
    }

private:
    const QMap<int, Server_AbstractPlayer *> &all;
    QSet<const Server_CardZone *> restored;
    QHash<Server_Card *, const Server_CardZone *> now;
};

/// Whether host and attachment will still name each other once @p cards are written.
bool attachmentsAddUp(const QHash<Server_Card *, Server_CardState> &cards,
                      const QSet<Server_Card *> &live,
                      const QList<Server_Card *> &toRetire)
{
    const auto hostOf = [&cards](Server_Card *card) {
        const auto state = cards.constFind(card);
        return state != cards.constEnd() ? state->parentCard : card->getParentCard();
    };
    const auto attachedTo = [&cards](Server_Card *card) {
        const auto state = cards.constFind(card);
        return state != cards.constEnd() ? state->attachedCards : card->getAttachedCards();
    };
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        Server_Card *card = it.key();
        const QList<Server_Card *> &attached = it.value().attachedCards;
        for (Server_Card *each : attached) {
            if (hostOf(each) != card) {
                return false;
            }
        }
        if (it.value().parentCard && !attachedTo(it.value().parentCard).contains(card)) {
            return false;
        }
        if (!live.contains(card)) {
            continue;
        }
        // The other way round: what is linked to it now and is not written stays linked.
        for (Server_Card *each : card->getAttachedCards()) {
            if (!cards.contains(each) && !toRetire.contains(each) && !attached.contains(each)) {
                return false;
            }
        }
        Server_Card *host = card->getParentCard();
        if (host && !cards.contains(host) && !toRetire.contains(host) && it.value().parentCard != host) {
            return false;
        }
    }
    return true;
}

/// Highest card id currently held by @p playerId (in that player's zones, owned by that player, or stashed/merged
/// into one of those cards), ignoring cards in @p excluded. -1 when none.
int maxLiveCardId(const Server_Game *game, int playerId, const QSet<Server_Card *> &excluded)
{
    QSet<const Server_Card *> seen;
    QList<const Server_Card *> pending;
    const auto visit = [&](const Server_Card *card) {
        if (card && !excluded.contains(const_cast<Server_Card *>(card)) && !seen.contains(card)) {
            seen.insert(card);
            pending.append(card);
        }
    };
    for (const Server_AbstractPlayer *player : game->getPlayers()) {
        const bool isPlayersZone = player->getPlayerId() == playerId;
        for (const Server_CardZone *zone : player->getZones()) {
            for (const Server_Card *card : zone->getCards()) {
                if (isPlayersZone || (card && card->getOwnerPlayerId() == playerId)) {
                    visit(card);
                }
            }
        }
    }
    int maxId = -1;
    while (!pending.isEmpty()) {
        const Server_Card *card = pending.takeLast();
        maxId = qMax(maxId, card->getId());
        visit(Access::stashOf(card));
        for (const Server_Card *merged : card->getMergedCards()) {
            visit(merged);
        }
    }
    return maxId;
}

/// Writes the given before-values back in place. Validates first: nothing changes unless every card, zone and player
/// is there to write to. @p entry is null when a whole snapshot is restored, which names every card itself.
bool writeBack(Server_Game *game,
               const QHash<Server_Card *, Server_CardState> &changed,
               QMap<ZoneKey, CardZoneState> zones,
               QMap<int, PlayerDelta> players,
               const GameStateDelta *entry,
               QList<Server_Card *> toRetire,
               QString *why,
               bool checkMoved = true)
{
    // A BoardEvalScope open around the restore holds facts of the state being undone. Dropped on every way out
    // (a refused write changed nothing, so that costs only a rebuild); restoreGameScalars and restoreRules, which run
    // after this, read no facts.
    struct DropEvalCache
    {
        Server_Game *game;
        ~DropEvalCache()
        {
            serverrules::invalidateActiveEvalCache(game);
        }
    } dropEvalCache{game};
    const bool perItemZones = entry && checkMoved;
    SnapshotRegistry &registry = game->snapshotRegistry();
    const QSet<Server_Card *> live = liveCards(game);
    const QMap<int, Server_AbstractPlayer *> all = game->getPlayers();
    const CardsMadeAgain madeAgain(game, live, toRetire);
    const Places places(all, zones);
    const auto refuse = [&](const QString &reason) {
        if (why) {
            *why = reason;
        }
        qWarning().noquote() << "writeBack:" << reason;
        return false;
    };
    const auto cardName = [](const Server_Card *card) {
        return card && !card->getFaceDown() ? card->getName() : QStringLiteral("a card");
    };
    const auto laterEntryTouching = [&](const Server_Card *card) -> QString {
        if (!entry) {
            return {};
        }
        int self = -1;
        for (int i = 0; i < game->resolveRecordCount(); ++i) {
            if (game->resolveRecordAt(i).delta.get() == entry) {
                self = i;
                break;
            }
        }
        if (self < 0) {
            return {};
        }
        const auto touches = [card](const GameStateDelta &delta) {
            Server_Card *p = const_cast<Server_Card *>(card);
            if (delta.cards.contains(p) || delta.added.contains(p) || delta.places.contains(card) ||
                delta.placesAfter.contains(card)) {
                return true;
            }
            for (const auto &z : delta.zones) {
                if (z.cards.contains(p)) {
                    return true;
                }
            }
            for (const auto &z : delta.zoneCardsAfter) {
                if (z.contains(p)) {
                    return true;
                }
            }
            return false;
        };
        const int id = card->getId();
        std::function<bool(const ResolveRecord &)> stepsTouch = [&](const ResolveRecord &record) {
            const auto stepTouches = [id](const ResolveUndoStep &step) {
                if (step.cardId == id || step.countered.cardId == id || step.drawnCardIds.contains(id) ||
                    step.milledCardIds.contains(id) || step.discardedCardIds.contains(id) ||
                    step.createdTokenIds.contains(id)) {
                    return true;
                }
                for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
                    if (snap.cardId == id) {
                        return true;
                    }
                }
                return false;
            };
            for (const ResolveUndoStep &step : record.steps) {
                if (stepTouches(step)) {
                    return true;
                }
            }
            for (const ResolveRecord &member : record.members) {
                if (member.spellCardId == id || member.spellMovedCardId == id || stepsTouch(member)) {
                    return true;
                }
            }
            return false;
        };
        for (int i = game->resolveRecordCount() - 1; i > self; --i) {
            const ResolveRecord &later = game->resolveRecordAt(i);
            const bool names = (later.delta && touches(*later.delta)) || later.spellCardId == id ||
                               later.spellMovedCardId == id || stepsTouch(later);
            if (names) {
                const QString label = later.displayName(false);
                if (!label.isEmpty()) {
                    return label;
                }
            }
        }
        return {};
    };
    const auto movedSince = [&](const Server_Card *card, const QString &what) {
        const QString blocker = laterEntryTouching(card);
        return refuse(blocker.isEmpty()
                          ? QStringLiteral("%1 %2; undo what came after it first").arg(cardName(card), what)
                          : QStringLiteral("%1 %2; undo \"%3\" first").arg(cardName(card), what, blocker));
    };

    QHash<Server_Card *, Server_CardState> cards;
    for (auto it = changed.constBegin(); it != changed.constEnd(); ++it) {
        // What a token was before goes to the one in its place now; one that never came back is gone.
        Server_Card *again =
            it.key()->getDestroyOnZoneChange() ? madeAgain.current(it.key(), it.value().zone) : nullptr;
        if (entry && it.key()->getDestroyOnZoneChange() && !live.contains(it.key()) && !again &&
            entry->placesAfter.contains(it.key())) {
            return refuse(QStringLiteral("a token changed by the entry is gone and was not made again"));
        }
        Server_Card *card = again ? again : it.key();
        if (entry && checkMoved && places.zoneOf(card) != places.zoneAt(entry->placesAfter.value(it.key(), NO_PLACE))) {
            return movedSince(card, QStringLiteral("has moved since this entry"));
        }
        Server_CardState state = it.value();
        if (again) {
            // Its id is the one it was made again with: the old one may belong to another card by now.
            state.id = again->getId();
        }
        cards.insert(card, state);
    }
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        if (!live.contains(it.key()) && !registry.isParked(it.key())) {
            return refuse(QStringLiteral("card %1 is neither in play nor parked").arg(it.value().id));
        }
        // restoreAll puts the stash pointer back, so the stashed card must still exist too.
        Server_Card *stash = it.value().stashedCard;
        if (stash && !cards.contains(stash) && !live.contains(stash) && !registry.isParked(stash)) {
            return refuse(QStringLiteral("the card stashed behind card %1 is gone").arg(it.value().id));
        }
        for (Server_Card *merged : it.value().mergedCards) {
            if (!cards.contains(merged) && !live.contains(merged) && !registry.isParked(merged)) {
                return refuse(QStringLiteral("a card merged into card %1 is gone").arg(it.value().id));
            }
        }
    }
    for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
        if (!all.contains(it.key().first) || !all.value(it.key().first)->getZones().contains(it.key().second)) {
            return refuse(QStringLiteral("a zone of the entry is gone"));
        }
    }
    // The zones, attachments and arrows name cards too, and those may be gone.
    const auto nowOf = [&](Server_Card *card, const Server_CardZone *zone) {
        return cards.contains(card) ? card : madeAgain.current(card, zone);
    };
    for (auto it = zones.begin(); it != zones.end(); ++it) {
        const Server_CardZone *zone = all.value(it.key().first)->getZones().value(it.key().second);
        QList<Server_Card *> remapped;
        QSet<Server_Card *> seen;
        remapped.reserve(it.value().cards.size());
        for (Server_Card *card : it.value().cards) {
            card = nowOf(card, zone);
            if (!card) {
                return refuse(QStringLiteral("a card that was in zone %1 is gone").arg(it.key().second));
            }
            if (!seen.contains(card)) {
                seen.insert(card);
                remapped.append(card);
            }
        }
        it.value().cards = remapped;
        for (auto &row : it.value().coordinateMap) {
            for (Server_Card *&card : row) {
                card = nowOf(card, zone);
                if (!card) {
                    return refuse(
                        QStringLiteral("a card that was in the grid of zone %1 is gone").arg(it.key().second));
                }
            }
        }
    }
    if (entry) {
        toRetire.append(places.unknownOnStack(cards, zones, toRetire));
    }
    // Per-item zone restore: only the entry's own cards move; newer cards stay, and a changed library stays strict.
    QMap<ZoneKey, QList<Server_Card *>> finalZoneCards;
    QMap<ZoneKey, QList<Server_Card *>> mappedAfter;
    if (perItemZones) {
        const auto zoneOf = [&](const ZoneKey &key) -> Server_CardZone * {
            const Server_AbstractPlayer *player = all.value(key.first, nullptr);
            return player ? player->getZones().value(key.second, nullptr) : nullptr;
        };
        for (auto it = zones.begin(); it != zones.end(); ++it) {
            const ZoneKey key = it.key();
            Server_CardZone *zone = zoneOf(key);
            if (!zone) {
                return refuse(QStringLiteral("a zone of the entry is gone"));
            }
            const QList<Server_Card *> &beforeCards = it.value().cards;
            QSet<Server_Card *> beforeSet;
            for (Server_Card *card : beforeCards) {
                beforeSet.insert(card);
            }
            QList<Server_Card *> afterCards;
            for (Server_Card *raw : entry->zoneCardsAfter.value(key)) {
                Server_Card *card = nowOf(raw, zone);
                if (!card) {
                    card = raw;
                }
                afterCards.append(card);
            }
            mappedAfter.insert(key, afterCards);
            QSet<Server_Card *> afterSet;
            for (Server_Card *card : afterCards) {
                afterSet.insert(card);
            }
            const QList<Server_Card *> current = zone->getCards();
            QSet<Server_Card *> currentSet;
            for (Server_Card *card : current) {
                currentSet.insert(card);
            }
            if (key.second == ZoneNames::DECK) {
                // The library stays strict: its order matters, so anything changed since the entry refuses.
                if (current != afterCards) {
                    Server_Card *culprit = nullptr;
                    for (Server_Card *card : current) {
                        if (!afterSet.contains(card)) {
                            culprit = card;
                            break;
                        }
                    }
                    if (!culprit) {
                        for (Server_Card *card : afterCards) {
                            if (!currentSet.contains(card)) {
                                culprit = card;
                                break;
                            }
                        }
                    }
                    if (!culprit) {
                        const auto mismatch =
                            std::mismatch(current.cbegin(), current.cend(), afterCards.cbegin(), afterCards.cend());
                        culprit = mismatch.first != current.cend()
                                      ? *mismatch.first
                                      : (mismatch.second != afterCards.cend() ? *mismatch.second : nullptr);
                    }
                    if (culprit) {
                        const QString blocker = laterEntryTouching(culprit);
                        return refuse(blocker.isEmpty()
                                          ? QStringLiteral("the library changed since this entry (%1); undo what "
                                                           "changed it first")
                                                .arg(cardName(culprit))
                                          : QStringLiteral("the library changed since this entry (%1); undo \"%2\" "
                                                           "first")
                                                .arg(cardName(culprit), blocker));
                    }
                    return refuse(QStringLiteral("the library changed since this entry; undo what changed it first"));
                }
                finalZoneCards.insert(key, beforeCards);
                continue;
            }
            // Cards the entry left in place must still be there; newer cards in the zone are kept.
            for (Server_Card *card : beforeCards) {
                if (afterSet.contains(card) && !currentSet.contains(card)) {
                    const QString blocker = laterEntryTouching(card);
                    return refuse(blocker.isEmpty()
                                      ? QStringLiteral("%1 is no longer in %2; undo what came after it first")
                                            .arg(cardName(card), key.second)
                                      : QStringLiteral("%1 is no longer in %2; undo \"%3\" first")
                                            .arg(cardName(card), key.second, blocker));
                }
            }
            QSet<Server_Card *> entryAdded;
            for (Server_Card *card : afterCards) {
                if (!beforeSet.contains(card)) {
                    entryAdded.insert(card);
                }
            }
            QSet<Server_Card *> entryRemoved;
            for (Server_Card *card : beforeCards) {
                if (!afterSet.contains(card)) {
                    entryRemoved.insert(card);
                }
            }
            QSet<Server_Card *> retiring;
            for (Server_Card *card : toRetire) {
                retiring.insert(card);
            }
            QList<Server_Card *> withoutAdded;
            for (Server_Card *card : current) {
                if (!entryAdded.contains(card) && !retiring.contains(card)) {
                    withoutAdded.append(card);
                }
            }
            // Restore the before order of the entry's zone, keeping newer cards at their place relative to the
            // surviving before cards.
            QList<Server_Card *> activeBefore;
            QHash<Server_Card *, int> activeBeforeIndex;
            for (Server_Card *card : beforeCards) {
                if (currentSet.contains(card) || entryRemoved.contains(card)) {
                    activeBeforeIndex.insert(card, activeBefore.size());
                    activeBefore.append(card);
                }
            }
            QList<QList<Server_Card *>> newerAtGap(activeBefore.size() + 1);
            int seenBefore = 0;
            for (Server_Card *card : withoutAdded) {
                const auto activeIt = activeBeforeIndex.constFind(card);
                if (activeIt != activeBeforeIndex.constEnd()) {
                    seenBefore = std::max(seenBefore, activeIt.value() + 1);
                } else {
                    newerAtGap[qBound(0, seenBefore, int(newerAtGap.size()) - 1)].append(card);
                }
            }
            QList<Server_Card *> finalCards;
            for (int gap = 0; gap <= activeBefore.size(); ++gap) {
                finalCards.append(newerAtGap.at(gap));
                if (gap < activeBefore.size()) {
                    finalCards.append(activeBefore.at(gap));
                }
            }
            finalZoneCards.insert(key, finalCards);
        }
        // A stack object newer than the entry must still be keepable; if its card cannot stay, say which blocks.
        if (entry->rules && entry->rules->stack && entry->rules->stackOrderAfter) {
            const QList<StackRef> &beforeOrder = std::get<0>(*entry->rules->stack);
            const QList<StackRef> &afterOrder = *entry->rules->stackOrderAfter;
            for (const StackRef &ref : game->stack().getStackOrder()) {
                if (beforeOrder.contains(ref) || afterOrder.contains(ref)) {
                    continue;
                }
                Server_Card *stackCard = nullptr;
                Server_CardZone *stackZone = zoneOf({ref.playerId, ZoneNames::STACK});
                for (Server_Card *card : stackZone ? stackZone->getCards() : QList<Server_Card *>()) {
                    if (card->getId() == ref.cardId) {
                        stackCard = card;
                        break;
                    }
                }
                const bool retired = stackCard && toRetire.contains(stackCard);
                const auto finalIt = finalZoneCards.constFind({ref.playerId, ZoneNames::STACK});
                const bool keptByZone =
                    finalIt == finalZoneCards.constEnd() || (stackCard && finalIt.value().contains(stackCard));
                if (!stackCard || (!retired && !keptByZone)) {
                    return refuse(QStringLiteral("a later %1 on the stack cannot be kept; undo what put it there first")
                                      .arg(stackCard ? cardName(stackCard) : QStringLiteral("object")));
                }
            }
        }
        // A newer mana action that names a card this entry moves cannot be kept with the card gone: refuse and say
        // which action blocks. (Its own actions are within manaActionsAfter and go with the entry.)
        QHash<int, QSet<int>> movedCardIds;
        QHash<int, QSet<int>> movedOntoStack;
        for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
            const QList<Server_Card *> &after = mappedAfter.value(it.key());
            for (Server_Card *card : it.value().cards) {
                if (!after.contains(card)) {
                    movedCardIds[it.key().first].insert(card->getId());
                }
            }
            for (Server_Card *card : after) {
                if (!it.value().cards.contains(card)) {
                    movedCardIds[it.key().first].insert(card->getId());
                    if (it.key().second == ZoneNames::STACK) {
                        movedOntoStack[it.key().first].insert(card->getId());
                    }
                }
            }
        }
        for (auto it = entry->manaActionsAfter.constBegin(); it != entry->manaActionsAfter.constEnd(); ++it) {
            auto *payer = qobject_cast<Server_Player *>(all.value(it.key(), nullptr));
            if (!payer) {
                continue;
            }
            for (const ManaRecord &record : Access::newerManaAfter(*payer, it.value())) {
                const QString blocking = movedCardNamedByManaRecord(record, it.key(), movedCardIds, movedOntoStack);
                if (!blocking.isEmpty()) {
                    return refuse(QStringLiteral("%1 was moved by this entry, but mana was made or spent on it since; "
                                                 "undo the mana for %1 first")
                                      .arg(blocking));
                }
            }
        }
    }
    if (perItemZones) {
        for (Server_Card *card : toRetire) {
            const Server_CardZone *zone = places.zoneOf(card);
            if (!zone || !places.restoredContains(zone)) {
                return refuse(QStringLiteral("%1 is in a zone that is not restored").arg(cardName(card)));
            }
        }
    } else if (entry && !places.zonesAddUp(cards, zones, toRetire)) {
        return refuse(QStringLiteral("the cards in a zone do not add up"));
    }
    // A host, attachment or arrow end that did not change itself. One that was in no zone then is only a leftover: when
    // it is gone, just the link to it is dropped.
    bool lost = false;
    Server_Card *lostCard = nullptr;
    const auto named = [&](Server_Card *card) -> Server_Card * {
        if (cards.contains(card)) {
            return card;
        }
        const ZoneKey place = entry ? entry->places.value(card, NO_PLACE) : NO_PLACE;
        if (place == NO_PLACE) {
            return live.contains(card) ? card : nullptr;
        }
        const Server_CardZone *zone = places.zoneAt(place);
        Server_Card *current = madeAgain.current(card, zone);
        if (!current || places.zoneOf(current) != zone) {
            lost = true;
            lostCard = card;
            return nullptr;
        }
        return current;
    };
    for (Server_CardState &state : cards) {
        if (state.parentCard) {
            state.parentCard = named(state.parentCard);
        }
        for (Server_Card *&attached : state.attachedCards) {
            attached = named(attached);
        }
        state.attachedCards.removeAll(nullptr);
    }
    for (PlayerDelta &delta : players) {
        if (!delta.arrows) {
            continue;
        }
        QList<ArrowValue> arrows;
        for (ArrowValue arrow : std::as_const(*delta.arrows)) {
            arrow.startCard = named(arrow.startCard);
            if (arrow.targetCard) {
                arrow.targetCard = named(arrow.targetCard);
                arrow.targetItem = arrow.targetCard;
            } else if (!isPlayer(game, arrow.targetItem)) {
                continue; // that player left
            }
            if (arrow.startCard && arrow.targetItem) {
                arrows.append(arrow);
            }
        }
        delta.arrows = arrows;
    }
    if (lost) {
        return movedSince(lostCard, QStringLiteral("is gone or has moved since this entry"));
    }
    if (entry && !attachmentsAddUp(cards, live, toRetire)) {
        return refuse(QStringLiteral("an attachment has changed since this entry; undo what changed it first"));
    }
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        const Server_AbstractPlayer *player = all.value(it.key(), nullptr);
        if (!player || ((it.value().ps || it.value().counters || it.value().mana) &&
                        !qobject_cast<const Server_Player *>(player))) {
            return refuse(QStringLiteral("a player of the entry is gone"));
        }
    }

    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        registry.unpark(it.key());
        // A parked stash goes back behind its card: the card owns it again, so the registry must let go of it.
        if (it.value().stashedCard) {
            registry.unpark(it.value().stashedCard);
        }
        for (Server_Card *merged : it.value().mergedCards) {
            registry.unpark(merged);
        }
        it.key()->restoreAll(it.value());
    }
    for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
        Server_CardZone *zone = all.value(it.key().first)->getZones().value(it.key().second);
        Access::restoreZone(*zone, it.value());
        const bool perItem = perItemZones && it.key().second != ZoneNames::DECK;
        if (perItem) {
            const QList<Server_Card *> finalCards = finalZoneCards.value(it.key());
            Access::setZoneCards(*zone, finalCards);
        }
        // A card that didn't change itself can have left and come back to another place on the grid (Undo mana).
        QSet<Server_Card *> placedInGrid;
        for (auto row = it.value().coordinateMap.constBegin(); row != it.value().coordinateMap.constEnd(); ++row) {
            for (auto place = row.value().constBegin(); place != row.value().constEnd(); ++place) {
                if (perItem && place.value()->getParentCard()) {
                    // A later entry attached this card to a host; leave its (-1, -1) coords and keep it off the grid.
                    Access::removeFromCoordMap(*zone, place.value(), place.key(), row.key());
                    continue;
                }
                place.value()->setCoords(place.key(), row.key());
                placedInGrid.insert(place.value());
            }
        }
        if (perItem && zone->hasCoords()) {
            for (Server_Card *card : finalZoneCards.value(it.key())) {
                if (!placedInGrid.contains(card) && !card->getParentCard()) {
                    // A card kept from a later action, or detached since before, gets its grid place back, or a free
                    // one.
                    Access::placeKeptGridCard(*zone, card);
                }
            }
        }
    }
    const QSet<Server_Card *> retiringSet(toRetire.cbegin(), toRetire.cend());
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        Server_AbstractPlayer *player = all.value(it.key());
        const PlayerDelta &delta = it.value();
        if (delta.ap) {
            AbstractPlayerScalars ap = *delta.ap;
            // #4693: keep nextCardId above every id still in use by this player (including cards kept from later
            // actions), so apply and reconcile share one rule and never hand out a duplicate id.
            ap.nextCardId = qMax(ap.nextCardId, maxLiveCardId(game, it.key(), retiringSet) + 1);
            Access::restoreScalars(*player, ap);
        }
        if (delta.arrows) {
            Access::restoreArrows(*player, *delta.arrows);
        }
        if (auto *p = qobject_cast<Server_Player *>(player)) {
            if (delta.ps) {
                Access::restoreScalars(*p, *delta.ps);
            }
            if (delta.counters) {
                Access::restoreCounters(*p, delta);
            }
            if (delta.mana) {
                Access::restoreMana(*p, *delta.mana, (entry && delta.manaAfter) ? &*delta.manaAfter : nullptr);
            }
        }
    }
    // A card being retired may still hold a card stashed behind it. That stash is either back in play now (it is
    // in the state just written) or itself in toRetire (liveCards follows the stash chain), so it is never the
    // retired card's to delete: let go of it first, or ~Server_Card would free it.
    for (Server_Card *card : toRetire) {
        card->takeStashedCard();
        card->takeMergedCards();
    }
    // An arrow drawn since to or from a card that goes away goes with it.
    if (!toRetire.isEmpty()) {
        for (Server_AbstractPlayer *player : all) {
            Access::dropArrowsOf(*player, toRetire);
        }
    }
    for (Server_Card *card : toRetire) {
        registry.retire(card, false);
    }
    return true;
}

} // namespace

GameStateSnapshot GameStateSnapshot::capture(const Server_Game *game)
{
    GameStateSnapshot snapshot;
    const QMap<int, Server_AbstractPlayer *> all = game->getPlayers();
    for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
        const Server_AbstractPlayer *player = it.value();
        for (const Server_CardZone *zone : player->getZones()) {
            snapshot.zones.insert({it.key(), zone->getName()}, Access::captureZone(*zone));
            for (Server_Card *card : zone->getCards()) {
                addCard(snapshot, card);
            }
        }
        snapshot.players.insert(it.key(), Access::capturePlayer(*player));
    }
    snapshot.game = captureGameScalars(game);
    snapshot.rules = captureRules(game);
    return snapshot;
}

GameStateSnapshot GameStateSnapshot::withoutGone(const Server_Game *game) const
{
    GameStateSnapshot out = *this;
    const QMap<int, Server_AbstractPlayer *> livePlayers = game->getPlayers();
    const QSet<Server_Card *> live = liveCards(game);
    QSet<int> livePlayerIds;
    QSet<const Server_CardZone *> liveZones;
    QHash<const Server_CardZone *, ZoneKey> liveZoneKeys;
    QMap<int, QSet<QString>> liveZoneNames;
    for (auto it = livePlayers.cbegin(); it != livePlayers.cend(); ++it) {
        livePlayerIds.insert(it.key());
        for (const Server_CardZone *zone : it.value()->getZones()) {
            liveZones.insert(zone);
            liveZoneKeys.insert(zone, {it.key(), zone->getName()});
            liveZoneNames[it.key()].insert(zone->getName());
        }
    }
    const auto keepReturned = [&](Server_Card *card) {
        const Server_CardState state = card->captureAll();
        out.cards.insert(card, state);
        const ZoneKey key = liveZoneKeys.value(state.zone, NO_PLACE);
        auto zone = out.zones.find(key);
        if (key == NO_PLACE || zone == out.zones.end()) {
            return;
        }
        if (!zone.value().cards.contains(card)) {
            zone.value().cards.append(card);
        }
        zone.value().coordinateMap[state.coord_y].insert(state.coord_x, card);
    };
    QSet<int> gonePlayers;
    for (auto it = players.cbegin(); it != players.cend(); ++it) {
        const int playerId = it.key();
        if (!livePlayerIds.contains(playerId)) {
            gonePlayers.insert(playerId);
            continue;
        }
        bool hadZones = false;
        bool hasLiveZone = false;
        for (auto zone = zones.cbegin(); zone != zones.cend(); ++zone) {
            if (zone.key().first != playerId) {
                continue;
            }
            hadZones = true;
            if (liveZoneNames.value(playerId).contains(zone.key().second)) {
                hasLiveZone = true;
            }
        }
        if (hadZones && !hasLiveZone) {
            gonePlayers.insert(playerId);
        }
    }
    QSet<const Server_Card *> goneCards;
    for (auto it = zones.cbegin(); it != zones.cend(); ++it) {
        if (!gonePlayers.contains(it.key().first) && liveZoneNames.value(it.key().first).contains(it.key().second)) {
            continue;
        }
        for (Server_Card *card : it.value().cards) {
            if (!card) {
                continue;
            }
            if (live.contains(card)) {
                // The card was in the leaving player's zone but is still in play (a stolen creature returned to its
                // owner): start it from right after the leave, in the zone it is in now, so the resolve neither
                // changed nor added it.
                keepReturned(card);
            } else {
                goneCards.insert(card);
            }
        }
        for (const auto &row : it.value().coordinateMap) {
            for (Server_Card *card : row) {
                if (!card) {
                    continue;
                }
                if (live.contains(card)) {
                    keepReturned(card);
                } else {
                    goneCards.insert(card);
                }
            }
        }
        out.zones.remove(it.key());
    }
    for (auto it = cards.cbegin(); it != cards.cend(); ++it) {
        const Server_CardState &state = it.value();
        if (gonePlayers.contains(state.ownerPlayerId) || (state.zone && !liveZones.contains(state.zone))) {
            if (live.contains(it.key())) {
                keepReturned(it.key());
            } else {
                goneCards.insert(it.key());
            }
        }
    }
    bool grew = true;
    while (grew) {
        grew = false;
        for (const Server_Card *gone : std::as_const(goneCards)) {
            const auto state = cards.constFind(const_cast<Server_Card *>(gone));
            if (state == cards.cend()) {
                continue;
            }
            if (state.value().stashedCard && !goneCards.contains(state.value().stashedCard)) {
                goneCards.insert(state.value().stashedCard);
                grew = true;
            }
            for (const Server_Card *merged : state.value().mergedCards) {
                if (merged && !goneCards.contains(merged)) {
                    goneCards.insert(merged);
                    grew = true;
                }
            }
        }
    }
    for (const Server_Card *gone : std::as_const(goneCards)) {
        out.cards.remove(const_cast<Server_Card *>(gone));
    }
    for (int playerId : std::as_const(gonePlayers)) {
        out.players.remove(playerId);
    }
    for (auto it = out.zones.begin(); it != out.zones.end(); ++it) {
        CardZoneState &zone = it.value();
        zone.cards.removeIf([&goneCards](const Server_Card *card) { return !card || goneCards.contains(card); });
        for (auto row = zone.coordinateMap.begin(); row != zone.coordinateMap.end();) {
            for (auto cell = row.value().begin(); cell != row.value().end();) {
                if (!cell.value() || goneCards.contains(cell.value())) {
                    cell = row.value().erase(cell);
                } else {
                    ++cell;
                }
            }
            if (row.value().isEmpty()) {
                row = zone.coordinateMap.erase(row);
            } else {
                ++row;
            }
        }
    }
    for (auto it = out.players.begin(); it != out.players.end(); ++it) {
        PlayerState &player = it.value();
        QList<ArrowValue> arrows;
        for (const ArrowValue &arrow : std::as_const(player.arrows)) {
            if ((arrow.startCard && goneCards.contains(arrow.startCard)) ||
                (arrow.targetCard && goneCards.contains(arrow.targetCard))) {
                continue;
            }
            if (!arrow.targetCard && arrow.targetItem) {
                bool liveTarget = false;
                for (auto live = livePlayers.cbegin(); live != livePlayers.cend(); ++live) {
                    if (static_cast<const Server_ArrowTarget *>(live.value()) == arrow.targetItem &&
                        !gonePlayers.contains(live.key())) {
                        liveTarget = true;
                        break;
                    }
                }
                if (!liveTarget) {
                    continue;
                }
            }
            arrows.append(arrow);
        }
        player.arrows = arrows;
    }
    const auto goneTarget = [&goneCards](const Server_ArrowTarget *target) {
        for (const Server_Card *gone : goneCards) {
            if (static_cast<const Server_ArrowTarget *>(gone) == target) {
                return true;
            }
        }
        return false;
    };
    for (auto it = out.cards.begin(); it != out.cards.end(); ++it) {
        Server_CardState &state = it.value();
        if (state.parentCard && goneCards.contains(state.parentCard)) {
            state.parentCard = nullptr;
        }
        state.attachedCards.removeIf([&goneCards](const Server_Card *card) { return goneCards.contains(card); });
        if (state.stashedCard && goneCards.contains(state.stashedCard)) {
            state.stashedCard = nullptr;
        }
        state.mergedCards.removeIf([&goneCards](const Server_Card *card) { return goneCards.contains(card); });
        if (state.offer_) {
            CardOfferState &offer = *state.offer_;
            if (offer.offeredTriggerSource && goneTarget(offer.offeredTriggerSource.data())) {
                offer.offeredTriggerSource = nullptr;
            }
            if (offer.originalHost && goneTarget(offer.originalHost.data())) {
                offer.originalHost = nullptr;
            }
        }
    }
    return out;
}

QSet<const Server_Card *> GameStateSnapshot::referencedCards() const
{
    QSet<const Server_Card *> out;
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        out.insert(it.key());
    }
    return out;
}

bool GameStateSnapshot::sameAs(const GameStateSnapshot &other) const
{
    if (cards.size() != other.cards.size() || zones != other.zones || players.size() != other.players.size() ||
        !(game == other.game) || bool(rules) != bool(other.rules) || (rules && !sameRules(*rules, *other.rules))) {
        return false;
    }
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        const auto o = other.cards.constFind(it.key());
        if (o == other.cards.constEnd() || !sameCard(it.value(), o.value())) {
            return false;
        }
    }
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        const auto o = other.players.constFind(it.key());
        if (o == other.players.constEnd()) {
            return false;
        }
        const PlayerState &a = it.value();
        const PlayerState &b = o.value();
        if (a.isPlayer != b.isPlayer || !(a.ap == b.ap) || !same(a.arrows, b.arrows) || !(a.ps == b.ps) ||
            !same(a.counters, b.counters) || !(a.mana == b.mana)) {
            return false;
        }
    }
    return true;
}

bool GameStateSnapshot::restore(Server_Game *game) const
{
    const QSet<Server_Card *> live = liveCards(game);
    QList<Server_Card *> toRetire;
    for (Server_Card *card : live) {
        if (!cards.contains(card)) {
            toRetire.append(card);
        }
    }
    QMap<int, PlayerDelta> deltas;
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        deltas.insert(it.key(), wholePlayer(it.value()));
    }
    if (!writeBack(game, cards, zones, deltas, nullptr, toRetire, nullptr)) {
        return false;
    }
    restoreGameScalars(game, this->game);
    if (rules) {
        restoreRules(game, *rules);
    }
    return true;
}

// ---- diff and apply -------------------------------------------------------------------------------------------------

GameStateDelta GameStateDelta::diff(const GameStateSnapshot &before, const GameStateSnapshot &after)
{
    GameStateDelta delta;
    for (auto it = before.cards.constBegin(); it != before.cards.constEnd(); ++it) {
        const auto other = after.cards.constFind(it.key());
        if (other == after.cards.constEnd() || !sameCard(it.value(), other.value())) {
            delta.cards.insert(it.key(), it.value());
            if (other != after.cards.constEnd()) {
                delta.cardsAfter.insert(it.key(), other.value());
            }
        }
    }
    for (auto it = after.cards.constBegin(); it != after.cards.constEnd(); ++it) {
        if (!before.cards.contains(it.key())) {
            delta.added.append(it.key());
            if (it.value().destroyOnZoneChange && it.key()->getSerial() != 0) {
                delta.addedSerials.insert(it.key()->getSerial());
            }
        }
    }
    for (auto it = before.zones.constBegin(); it != before.zones.constEnd(); ++it) {
        const auto other = after.zones.constFind(it.key());
        if (other == after.zones.constEnd() || !(it.value() == other.value())) {
            delta.zones.insert(it.key(), it.value());
            delta.zoneCardsAfter.insert(it.key(),
                                        other == after.zones.constEnd() ? QList<Server_Card *>() : other.value().cards);
        }
    }
    for (auto it = after.players.constBegin(); it != after.players.constEnd(); ++it) {
        if (it.value().isPlayer) {
            delta.manaActionsAfter.insert(it.key(), it.value().mana.actionsRecorded);
        }
    }
    for (auto it = before.players.constBegin(); it != before.players.constEnd(); ++it) {
        const auto other = after.players.constFind(it.key());
        if (other == after.players.constEnd()) {
            delta.players.insert(it.key(), wholePlayer(it.value()));
            continue;
        }
        const PlayerState &a = it.value();
        const PlayerState &b = other.value();
        PlayerDelta pd;
        if (!(a.ap == b.ap)) {
            pd.ap = a.ap;
        }
        if (!same(a.arrows, b.arrows)) {
            pd.arrows = a.arrows;
        }
        if (a.isPlayer && (!b.isPlayer || !(a.ps == b.ps))) {
            pd.ps = a.ps;
        }
        if (a.isPlayer && (!b.isPlayer || !(a.mana == b.mana))) {
            pd.mana = a.mana;
            pd.manaAfter = b.isPlayer ? b.mana : ManaState{};
        }
        if (a.isPlayer && (!b.isPlayer || !same(a.counters, b.counters))) {
            pd.counters = a.counters;
            pd.countersAfterAll.emplace();
            if (b.isPlayer) {
                for (const CounterValue &value : b.counters) {
                    pd.countersAfterAll->insert(value.id, value.count);
                }
            }
        }
        if (pd.counters) {
            pd.counters->clear();
            pd.countersAfter.emplace();
            for (const CounterValue &value : a.counters) {
                if (!b.counters.contains(value)) {
                    pd.counters->append(value);
                }
            }
            for (const CounterValue &value : b.counters) {
                if (!a.counters.contains(value)) {
                    pd.countersAfter->insert(value.id, value.count);
                }
            }
        }
        if (!pd.isEmpty()) {
            delta.players.insert(it.key(), pd);
        }
    }
    // Where the cards it names were: undoing it is only right while they are still there.
    const auto placesIn = [](const GameStateSnapshot &snapshot) {
        QHash<const Server_Card *, ZoneKey> places;
        for (auto it = snapshot.zones.constBegin(); it != snapshot.zones.constEnd(); ++it) {
            for (const Server_Card *card : it.value().cards) {
                places.insert(card, it.key());
            }
        }
        return places;
    };
    QHash<const Server_Card *, ZoneKey> placesBefore;
    if (!delta.cards.isEmpty() || !delta.added.isEmpty() || !delta.players.isEmpty()) {
        placesBefore = placesIn(before);
        const QHash<const Server_Card *, ZoneKey> placesNow = placesIn(after);
        const auto noteAfter = [&](const Server_Card *card) {
            const auto place = placesNow.constFind(card);
            if (place != placesNow.constEnd()) {
                delta.placesAfter.insert(card, place.value());
            }
        };
        for (auto it = delta.cards.constBegin(); it != delta.cards.constEnd(); ++it) {
            noteAfter(it.key());
        }
        for (const QPointer<Server_Card> &addedCard : std::as_const(delta.added)) {
            noteAfter(addedCard.data());
        }
    }
    const auto notePlace = [&](const Server_Card *card) {
        const auto place = placesBefore.constFind(card);
        if (place != placesBefore.constEnd()) {
            delta.places.insert(card, place.value());
        }
    };
    for (const Server_CardState &state : std::as_const(delta.cards)) {
        notePlace(state.parentCard);
        for (const Server_Card *attached : state.attachedCards) {
            notePlace(attached);
        }
    }
    for (const PlayerDelta &player : std::as_const(delta.players)) {
        for (const ArrowValue &arrow : player.arrows.value_or(QList<ArrowValue>())) {
            notePlace(arrow.startCard);
            notePlace(arrow.targetCard);
        }
    }
    if (!(before.game == after.game)) {
        delta.game = before.game;
        delta.gameAfter = after.game;
    }
    if (before.rules && after.rules) {
        const bool turnMoved = before.game.turnNumber != after.game.turnNumber ||
                               before.game.activePlayer != after.game.activePlayer ||
                               before.game.activePhase != after.game.activePhase;
        delta.rules = diffRules(*before.rules, *after.rules, turnMoved);
        if (delta.rules) {
            delta.rulesAfter = after.rules;
        }
    }
    return delta;
}

bool GameStateDelta::isEmpty() const
{
    return cards.isEmpty() && added.isEmpty() && zones.isEmpty() && players.isEmpty() && !game && !rules;
}

QSet<const Server_Card *> GameStateDelta::referencedCards() const
{
    QSet<const Server_Card *> out;
    // Held, so no other card can get the address of one that is gone.
    for (const QPointer<Server_Card> &addedCard : added) {
        if (addedCard) {
            out.insert(addedCard.data());
        }
    }
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        out.insert(it.key());
        // apply() points the card back at its stash, so the stash must be kept alive too, even when it is unchanged
        // and so not a key here.
        if (it.value().stashedCard) {
            out.insert(it.value().stashedCard);
        }
        for (Server_Card *merged : it.value().mergedCards) {
            out.insert(merged);
        }
        if (it.value().parentCard) {
            out.insert(it.value().parentCard);
        }
        for (Server_Card *attached : it.value().attachedCards) {
            out.insert(attached);
        }
    }
    // The zones and arrows name cards that did not change themselves. A token among them can be destroyed, and made
    // again by a later undo, before this delta is applied.
    for (const CardZoneState &zone : zones) {
        for (Server_Card *card : zone.cards) {
            out.insert(card);
        }
    }
    for (const QList<Server_Card *> &cardsAfter : zoneCardsAfter) {
        for (Server_Card *card : cardsAfter) {
            out.insert(card);
        }
    }
    for (const PlayerDelta &player : players) {
        for (const ArrowValue &arrow : player.arrows.value_or(QList<ArrowValue>())) {
            out.insert(arrow.startCard);
            if (arrow.targetCard) {
                out.insert(arrow.targetCard);
            }
        }
    }
    return out;
}

QSet<const Server_Card *> GameStateDelta::recordReferencedCards() const
{
    QSet<const Server_Card *> out;
    // Cards that changed during the record are kept for reconcile/undo. Cards only named by its zones or arrows (and
    // cards the record added) are not: holding those would keep a token parked after it leaves the battlefield,
    // changing its object identity and the effects that follow it.
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        out.insert(it.key());
        if (it.value().stashedCard) {
            out.insert(it.value().stashedCard);
        }
        for (Server_Card *merged : it.value().mergedCards) {
            out.insert(merged);
        }
        if (it.value().parentCard) {
            out.insert(it.value().parentCard);
        }
        for (Server_Card *attached : it.value().attachedCards) {
            out.insert(attached);
        }
    }
    return out;
}

GameStateDelta GameStateDelta::withoutGone(const Server_Game *game) const
{
    GameStateDelta out = *this;
    const QMap<int, Server_AbstractPlayer *> livePlayers = game->getPlayers();
    const QSet<Server_Card *> live = liveCards(game);
    QMap<int, QSet<QString>> liveZoneNames;
    QHash<const Server_CardZone *, ZoneKey> liveZoneKeys;
    for (auto it = livePlayers.cbegin(); it != livePlayers.cend(); ++it) {
        for (const Server_CardZone *zone : it.value()->getZones()) {
            liveZoneNames[it.key()].insert(zone->getName());
            liveZoneKeys.insert(zone, {it.key(), zone->getName()});
        }
    }
    const auto playerGone = [&](int playerId) {
        const Server_AbstractPlayer *player = livePlayers.value(playerId, nullptr);
        return !player || player->getZones().isEmpty();
    };
    const auto zoneGone = [&](const ZoneKey &key) {
        return playerGone(key.first) || !liveZoneNames.value(key.first).contains(key.second);
    };
    for (auto it = out.cards.begin(); it != out.cards.end();) {
        if (live.contains(it.key())) {
            ++it;
        } else {
            it = out.cards.erase(it);
        }
    }
    for (auto it = out.cardsAfter.begin(); it != out.cardsAfter.end();) {
        if (live.contains(const_cast<Server_Card *>(it.key()))) {
            ++it;
        } else {
            it = out.cardsAfter.erase(it);
        }
    }
    out.added.removeIf([&live](const QPointer<Server_Card> &card) { return !card || !live.contains(card.data()); });
    for (auto it = out.zones.begin(); it != out.zones.end();) {
        if (zoneGone(it.key())) {
            it = out.zones.erase(it);
            continue;
        }
        CardZoneState &zone = it.value();
        zone.cards.removeIf(
            [&live](const Server_Card *card) { return !card || !live.contains(const_cast<Server_Card *>(card)); });
        for (auto row = zone.coordinateMap.begin(); row != zone.coordinateMap.end();) {
            for (auto cell = row.value().begin(); cell != row.value().end();) {
                if (!cell.value() || !live.contains(cell.value())) {
                    cell = row.value().erase(cell);
                } else {
                    ++cell;
                }
            }
            if (row.value().isEmpty()) {
                row = zone.coordinateMap.erase(row);
            } else {
                ++row;
            }
        }
        ++it;
    }
    for (auto it = out.zoneCardsAfter.begin(); it != out.zoneCardsAfter.end();) {
        if (zoneGone(it.key())) {
            it = out.zoneCardsAfter.erase(it);
        } else {
            it.value().removeIf(
                [&live](const Server_Card *card) { return !card || !live.contains(const_cast<Server_Card *>(card)); });
            ++it;
        }
    }
    for (auto it = out.manaActionsAfter.begin(); it != out.manaActionsAfter.end();) {
        if (playerGone(it.key())) {
            it = out.manaActionsAfter.erase(it);
        } else {
            ++it;
        }
    }
    // A card that was in a leaving player's zone but is still in play (a stolen creature returned to its owner)
    // belongs to the live zone's start list too, so a hand-written step that restores the zone keeps it.
    for (auto it = out.cards.begin(); it != out.cards.end(); ++it) {
        const Server_CardState &state = it.value();
        if (!state.zone || liveZoneKeys.contains(state.zone)) {
            continue;
        }
        Server_Card *card = it.key();
        const Server_CardState current = card->captureAll();
        const ZoneKey key = liveZoneKeys.value(current.zone, NO_PLACE);
        auto zone = out.zones.find(key);
        if (key == NO_PLACE || zone == out.zones.end()) {
            continue;
        }
        if (!zone.value().cards.contains(card)) {
            zone.value().cards.append(card);
        }
        zone.value().coordinateMap[current.coord_y].insert(current.coord_x, card);
    }
    const auto goneCard = [&live](const Server_Card *card) {
        return card && !live.contains(const_cast<Server_Card *>(card));
    };
    const auto goneTarget = [&goneCard](const Server_ArrowTarget *target) {
        if (!target) {
            return false;
        }
        const auto *card = dynamic_cast<const Server_Card *>(target);
        return card && goneCard(card);
    };
    for (auto it = out.players.begin(); it != out.players.end();) {
        if (playerGone(it.key())) {
            it = out.players.erase(it);
            continue;
        }
        PlayerDelta &player = it.value();
        if (player.arrows) {
            QList<ArrowValue> arrows;
            for (const ArrowValue &arrow : std::as_const(*player.arrows)) {
                if (goneCard(arrow.startCard) || goneCard(arrow.targetCard)) {
                    continue;
                }
                if (!arrow.targetCard && arrow.targetItem) {
                    bool liveTarget = false;
                    for (auto livePlayer = livePlayers.cbegin(); livePlayer != livePlayers.cend(); ++livePlayer) {
                        if (static_cast<const Server_ArrowTarget *>(livePlayer.value()) == arrow.targetItem &&
                            !playerGone(livePlayer.key())) {
                            liveTarget = true;
                            break;
                        }
                    }
                    if (!liveTarget) {
                        continue;
                    }
                }
                arrows.append(arrow);
            }
            player.arrows = arrows;
        }
        ++it;
    }
    for (auto it = out.places.begin(); it != out.places.end();) {
        if (!live.contains(const_cast<Server_Card *>(it.key())) || zoneGone(it.value())) {
            it = out.places.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = out.placesAfter.begin(); it != out.placesAfter.end();) {
        if (!live.contains(const_cast<Server_Card *>(it.key())) || zoneGone(it.value())) {
            it = out.placesAfter.erase(it);
        } else {
            ++it;
        }
    }
    const auto cleanState = [&goneCard, &goneTarget](Server_CardState &state) {
        if (goneCard(state.parentCard)) {
            state.parentCard = nullptr;
        }
        state.attachedCards.removeIf(goneCard);
        if (goneCard(state.stashedCard)) {
            state.stashedCard = nullptr;
        }
        state.mergedCards.removeIf(goneCard);
        if (state.offer_) {
            CardOfferState &offer = *state.offer_;
            if (offer.offeredTriggerSource && goneTarget(offer.offeredTriggerSource.data())) {
                offer.offeredTriggerSource = nullptr;
            }
            if (offer.originalHost && goneTarget(offer.originalHost.data())) {
                offer.originalHost = nullptr;
            }
        }
    };
    for (auto it = out.cards.begin(); it != out.cards.end(); ++it) {
        cleanState(it.value());
    }
    for (auto it = out.cardsAfter.begin(); it != out.cardsAfter.end(); ++it) {
        cleanState(it.value());
    }
    return out;
}

QSet<const Server_Card *> GameStateDelta::movedCards() const
{
    QSet<const Server_Card *> moved;
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        const auto after = cardsAfter.constFind(it.key());
        // Check zoneChanges (CR 400.7), not the zone pointer, so a battlefield-to-battlefield controller change keeps
        // the same object in the paused resolve's delta.
        if (after == cardsAfter.constEnd() || !same(it.value().rules.zoneChanges, after.value().rules.zoneChanges)) {
            moved.insert(it.key());
        }
    }
    return moved;
}

GameStateDelta GameStateDelta::withoutMoved(const QSet<const Server_Card *> &moved) const
{
    GameStateDelta out = *this;
    if (moved.isEmpty()) {
        return out;
    }
    const auto isMoved = [&moved](const Server_Card *card) { return card && moved.contains(card); };
    const auto isMovedTarget = [&isMoved](const Server_ArrowTarget *target) {
        const auto *card = dynamic_cast<const Server_Card *>(target);
        return card && isMoved(card);
    };
    for (const Server_Card *card : moved) {
        auto *mutableCard = const_cast<Server_Card *>(card);
        out.cards.remove(mutableCard);
        out.cardsAfter.remove(card);
        out.places.remove(card);
        out.placesAfter.remove(card);
    }
    out.added.removeIf([&isMoved](const QPointer<Server_Card> &card) { return isMoved(card.data()); });
    for (auto it = out.players.begin(); it != out.players.end(); ++it) {
        PlayerDelta &player = it.value();
        if (!player.arrows) {
            continue;
        }
        QList<ArrowValue> kept;
        for (const ArrowValue &arrow : std::as_const(*player.arrows)) {
            if (!isMoved(arrow.startCard) && !isMoved(arrow.targetCard)) {
                kept.append(arrow);
            }
        }
        player.arrows = kept;
    }
    const auto cleanLinks = [&isMoved, &isMovedTarget](Server_CardState &state) {
        if (isMoved(state.parentCard)) {
            state.parentCard = nullptr;
        }
        state.attachedCards.removeIf(isMoved);
        if (isMoved(state.stashedCard)) {
            state.stashedCard = nullptr;
        }
        state.mergedCards.removeIf(isMoved);
        if (state.offer_) {
            CardOfferState &offer = *state.offer_;
            if (offer.offeredTriggerSource && isMovedTarget(offer.offeredTriggerSource.data())) {
                offer.offeredTriggerSource = nullptr;
            }
            if (offer.originalHost && isMovedTarget(offer.originalHost.data())) {
                offer.originalHost = nullptr;
            }
        }
    };
    for (auto it = out.cards.begin(); it != out.cards.end(); ++it) {
        cleanLinks(it.value());
    }
    for (auto it = out.cardsAfter.begin(); it != out.cardsAfter.end(); ++it) {
        cleanLinks(it.value());
    }
    return out;
}

QHash<const Server_Card *, ZoneKey> GameStateDelta::relocatedCards() const
{
    QHash<const Server_Card *, ZoneKey> relocated;
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        const auto after = cardsAfter.constFind(it.key());
        if (after == cardsAfter.constEnd() || !same(it.value().rules.zoneChanges, after.value().rules.zoneChanges)) {
            continue;
        }
        if (!same(it.value().zone, after.value().zone)) {
            const auto place = placesAfter.constFind(it.key());
            if (place != placesAfter.constEnd()) {
                relocated.insert(it.key(), place.value());
            }
        }
    }
    return relocated;
}

GameStateDelta GameStateDelta::withRelocatedPlaces(const QHash<const Server_Card *, ZoneKey> &relocated) const
{
    GameStateDelta out = *this;
    for (auto it = relocated.constBegin(); it != relocated.constEnd(); ++it) {
        if (out.places.contains(it.key())) {
            out.places.insert(it.key(), it.value());
        }
    }
    return out;
}

bool GameStateDelta::apply(Server_Game *game, QString *why) const
{
    const QSet<Server_Card *> live = liveCards(game);
    // A token that is gone may have been made again by an earlier undo.
    const QList<Server_Card *> none;
    const CardsMadeAgain madeAgain(game, live, none);
    QList<Server_Card *> toRetire;
    for (const QPointer<Server_Card> &addedCard : added) {
        Server_Card *card = addedCard.data();
        if (!card) {
            continue; // the token the record made already left
        }
        const ZoneKey place = placesAfter.value(card, NO_PLACE);
        const Server_AbstractPlayer *player = game->getPlayers().value(place.first, nullptr);
        Server_Card *current = madeAgain.current(card, player ? player->getZones().value(place.second) : nullptr);
        if (!current) {
            if (why) {
                *why = QStringLiteral("a token this entry made is gone; undo what removed it first");
            }
            return false;
        }
        toRetire.append(current);
    }
    if (!writeBack(game, cards, zones, players, this, toRetire, why)) {
        return false;
    }
    if (this->game) {
        restoreGameScalars(game, *this->game);
    }
    if (rules) {
        restoreRules(game, *rules);
    }
    return true;
}

GameStateDelta GameStateDelta::mergedWith(const GameStateDelta &later) const
{
    GameStateDelta out;
    out.cards = cards;
    out.cardsAfter = cardsAfter;
    for (auto it = later.cards.constBegin(); it != later.cards.constEnd(); ++it) {
        if (!out.cards.contains(it.key())) {
            out.cards.insert(it.key(), it.value());
        }
        const auto after = later.cardsAfter.constFind(it.key());
        if (after != later.cardsAfter.constEnd()) {
            out.cardsAfter.insert(it.key(), after.value());
        } else {
            out.cardsAfter.remove(it.key());
        }
    }
    out.added = added;
    out.addedSerials = addedSerials;
    for (const QPointer<Server_Card> &card : later.added) {
        if (!out.added.contains(card)) {
            out.added.append(card);
        }
    }
    out.addedSerials.unite(later.addedSerials);
    out.zones = zones;
    out.zoneCardsAfter = zoneCardsAfter;
    for (auto it = later.zones.constBegin(); it != later.zones.constEnd(); ++it) {
        if (!out.zones.contains(it.key())) {
            out.zones.insert(it.key(), it.value());
        }
        const auto after = later.zoneCardsAfter.constFind(it.key());
        if (after != later.zoneCardsAfter.constEnd()) {
            out.zoneCardsAfter.insert(it.key(), after.value());
        }
    }
    out.manaActionsAfter = manaActionsAfter;
    for (auto it = later.manaActionsAfter.constBegin(); it != later.manaActionsAfter.constEnd(); ++it) {
        out.manaActionsAfter.insert(it.key(), std::max(out.manaActionsAfter.value(it.key(), 0), it.value()));
    }
    out.players = players;
    for (auto it = later.players.constBegin(); it != later.players.constEnd(); ++it) {
        auto dst = out.players.find(it.key());
        if (dst == out.players.end()) {
            out.players.insert(it.key(), it.value());
            continue;
        }
        const PlayerDelta &src = it.value();
        PlayerDelta &pd = *dst;
        if (!pd.ap && src.ap) {
            pd.ap = src.ap;
        }
        if (!pd.arrows && src.arrows) {
            pd.arrows = src.arrows;
        }
        if (!pd.ps && src.ps) {
            pd.ps = src.ps;
        }
        if (!pd.mana && src.mana) {
            pd.mana = src.mana;
            pd.manaAfter = src.manaAfter;
        } else if (pd.mana && src.manaAfter) {
            pd.manaAfter = src.manaAfter;
        }
        if (!pd.counters && src.counters) {
            pd.counters = src.counters;
            pd.countersAfter = src.countersAfter;
            pd.countersAfterAll = src.countersAfterAll;
        } else if (pd.counters && src.counters) {
            QSet<int> have;
            for (const CounterValue &value : *pd.counters) {
                have.insert(value.id);
            }
            for (const CounterValue &value : *src.counters) {
                if (!have.contains(value.id) && !(pd.countersAfter && pd.countersAfter->contains(value.id))) {
                    pd.counters->append(value);
                }
            }
            if (src.countersAfter) {
                if (!pd.countersAfter) {
                    pd.countersAfter.emplace();
                }
                for (auto after = src.countersAfter->constBegin(); after != src.countersAfter->constEnd(); ++after) {
                    pd.countersAfter->insert(after.key(), after.value());
                }
            }
            if (src.countersAfterAll) {
                if (!pd.countersAfterAll) {
                    pd.countersAfterAll.emplace();
                }
                for (auto after = src.countersAfterAll->constBegin(); after != src.countersAfterAll->constEnd();
                     ++after) {
                    pd.countersAfterAll->insert(after.key(), after.value());
                }
            }
        }
    }
    out.places = places;
    for (auto it = later.places.constBegin(); it != later.places.constEnd(); ++it) {
        if (!out.places.contains(it.key())) {
            out.places.insert(it.key(), it.value());
        }
    }
    out.placesAfter = later.placesAfter;
    for (auto it = placesAfter.constBegin(); it != placesAfter.constEnd(); ++it) {
        if (!out.placesAfter.contains(it.key())) {
            out.placesAfter.insert(it.key(), it.value());
        }
    }
    if (game) {
        out.game = game;
    } else if (later.game) {
        out.game = later.game;
    }
    out.gameAfter = later.game ? later.gameAfter : gameAfter;
    if (rules && later.rules) {
        out.rules = mergedRules(*rules, *later.rules);
    } else if (rules) {
        out.rules = rules;
    } else if (later.rules) {
        out.rules = later.rules;
    }
    out.rulesAfter = later.rules ? later.rulesAfter : rulesAfter;
    out.payerId = payerId >= 0 ? payerId : later.payerId;
    out.payerSerial = payerId >= 0 ? payerSerial : later.payerSerial;
    return out;
}

namespace
{
int counterLeast(const Server_Player *player, int counterId)
{
    return player && player->manaTypeForCounter(counterId) >= 0 ? 0 : std::numeric_limits<int>::min();
}

int counterTarget(const Server_Player *player, const CounterValue &before, int afterCount, int baseCount)
{
    const qint64 count = qint64(baseCount) + before.count - afterCount;
    return int(qBound(qint64(counterLeast(player, before.id)), count, qint64(std::numeric_limits<int>::max())));
}

template <class T> T reconcileField(const T &before, const T &after, const T &base, const T &now)
{
    if (rsame(now, before)) {
        return now;
    }
    if (rsame(now, after) && rsame(base, after)) {
        return before;
    }
    if (!rsame(base, now)) {
        return now; // changed by a hand-written step
    }
    if (!rsame(base, after)) {
        return now; // changed after the record
    }
    return before;
}

/// The card-state fields use the same merge rule, with the snapshot comparison (`same`) for their types.
template <class T> T reconcileCardField(const T &before, const T &after, const T &base, const T &now)
{
    if (same(now, before)) {
        return now;
    }
    if (same(now, after) && same(base, after)) {
        return before;
    }
    if (!same(base, now)) {
        return now; // changed by a hand-written step
    }
    if (!same(base, after)) {
        return now; // changed after the record
    }
    return before;
}

/// Reconciles CardRulesState field-by-field so a hand-written undo step touching one field (e.g. phasedOut or
/// damage) does not suppress restoring the rest of the card's rules state. Fields intentionally excluded from
/// same(CardRulesState) in game_state_same.h stay at @p now.
CardRulesState reconcileCardRulesState(const CardRulesState &before,
                                       const CardRulesState &after,
                                       const CardRulesState &base,
                                       const CardRulesState &now)
{
    [[maybe_unused]] const auto
        &[activeFace_, summoningSick_, controlStamp_, hasteReported_, exiledByReported_, eotBuffsReported_,
          grantedKeywordsReported_, attackGoadedBy_, attackGoadedByIds_, attackMustAttack_, attackGoadedByReported_,
          attackMustAttackReported_, manaReported_, manaReportedValid_, damage_, copyOf_, departedCopyOf_,
          departedZoneChanges_, departedAttachedTo_, departedAttachedToZoneChanges_, departedAttachedToHostZoneChanges_,
          copyMods_, tempCopy_, tempCopyDuration_, tempBeforeCopyOf_, tempBeforeNote_, tempBeforeMods_,
          etbReplacementApplied_, etbCountersApplied_, enteredWith_, monstrous_, ringBearer_, gainedTriggers_,
          chosenType_, chosenColor_, notedMana_, chosenPlayerId_, chosenName_, chosenNameSecret_, chosenNames_,
          chosenNumber_, chosenNumberSecret_, chosenParity_, chosenParitySequence_, pendingEnterDraw_, chosenMode_,
          pairedWith_, charmPicks_, chosenCards_, imprintedCards_, rememberedCards_, rememberedPlayers_,
          rememberedKnown_, rememberedMissed_, departedMemory_, departedStats_, notedCards_, castFromZone_,
          castTaxOwed_, castInOwnMainPhase_, castOption_, castOptionExilesOnLeave_, castOptionLeaveReason_, madness_,
          foretoldEpoch_, foretoldGrantedCost_, plottedEpoch_, faceDownBy_, suspendCastBy_, exiledByPlayerId_,
          surveilledEpoch_, exileInsteadOfGrave_, spellResolved_, enteredCastFrom_, enteredAnnouncedCounts_, castModes_,
          castModesChosen_, extraCostChoice_, announcedNumber_, announcedCounts_, splicedCardIds_, splicedCardNames_,
          spliceChosen_, unearthed_, xPaid_, costCountersRemoved_, costRollResult_, costRollName_, manaSpent_,
          convoked_, convokedObjects_, spendMatchesPrintedCost_, spentFrom_, altCostPaid_, altCostKind_, cleaveCast_,
          timesKicked_, timesReplicated_, timesCostRepeated_, optionalCostPaid_, bargained_, teamwork_, giftPromisedTo_,
          rolledResults_, storedDice_, randomChoiceOffers_, vanishedTargets_, vanishedFacts_, buybackPaid_, castAs_,
          mayFlashSacrificed_, paidSacrificed_, paidDiscarded_, combatBlockSnapshot_, paidExiled_, paidRevealed_,
          devoured_, paidReturned_, paidTapped_, paidTappedObjects_, paidSacrificedObjects_, paidDiscardedObjects_,
          paidExiledObjects_, loyaltyPaidEpoch_, loyaltyPaidCount_, activationEpoch_, activationCounts_,
          gameActivationCounts_, activationCountedEpoch_, activationCounted_, activationCountedEffectKey_, resolving_,
          phasedOut_, phasedOutIndirectly_, phasedOutHeld_, doesntUntapOnce_, exerted_, returnAtUntap_, renowned_,
          enterHaste_, tributePaid_, tributeDeclined_, saddledEpoch_, saddlerEpoch_, saddledMountIds_, crewedEpoch_,
          pendingCrewCount_, suspected_, prepared_, solved_, plotted_, harnessed_, unlockedDoors_, zoneChanges_,
          timestamp_, stackStamp_, defaultControllerId_, exhausted_, exhaustKey_, exhaustSourceZoneChanges_,
          offeredSourceZoneChanges_, offeredSourceOnBattlefield_, offeredSourceSerial_, offeredChosenNumber_,
          offeredSourceFacts_, mayLookFaceDownPlayers_] = before;
    CardRulesState out = now;
#define RECONCILE_RULES_FIELD(f) out.f = reconcileCardField(before.f, after.f, base.f, now.f)
    RECONCILE_RULES_FIELD(activeFace);
    RECONCILE_RULES_FIELD(summoningSick);
    RECONCILE_RULES_FIELD(hasteReported);
    RECONCILE_RULES_FIELD(exiledByReported);
    RECONCILE_RULES_FIELD(damage);
    RECONCILE_RULES_FIELD(copyOf);
    RECONCILE_RULES_FIELD(departedCopyOf);
    RECONCILE_RULES_FIELD(departedZoneChanges);
    RECONCILE_RULES_FIELD(departedAttachedTo);
    RECONCILE_RULES_FIELD(departedAttachedToZoneChanges);
    RECONCILE_RULES_FIELD(departedAttachedToHostZoneChanges);
    RECONCILE_RULES_FIELD(copyMods);
    RECONCILE_RULES_FIELD(tempCopy);
    RECONCILE_RULES_FIELD(tempCopyDuration);
    RECONCILE_RULES_FIELD(tempBeforeCopyOf);
    RECONCILE_RULES_FIELD(tempBeforeNote);
    RECONCILE_RULES_FIELD(tempBeforeMods);
    RECONCILE_RULES_FIELD(etbReplacementApplied);
    RECONCILE_RULES_FIELD(etbCountersApplied);
    RECONCILE_RULES_FIELD(enteredWith);
    RECONCILE_RULES_FIELD(monstrous);
    RECONCILE_RULES_FIELD(ringBearer);
    RECONCILE_RULES_FIELD(gainedTriggers);
    RECONCILE_RULES_FIELD(chosenType);
    RECONCILE_RULES_FIELD(chosenColor);
    RECONCILE_RULES_FIELD(notedMana);
    RECONCILE_RULES_FIELD(chosenPlayerId);
    RECONCILE_RULES_FIELD(chosenName);
    RECONCILE_RULES_FIELD(chosenNameSecret);
    RECONCILE_RULES_FIELD(chosenNames);
    RECONCILE_RULES_FIELD(chosenNumber);
    RECONCILE_RULES_FIELD(chosenNumberSecret);
    RECONCILE_RULES_FIELD(chosenParity);
    RECONCILE_RULES_FIELD(chosenParitySequence);
    RECONCILE_RULES_FIELD(pendingEnterDraw);
    RECONCILE_RULES_FIELD(chosenMode);
    RECONCILE_RULES_FIELD(pairedWith);
    RECONCILE_RULES_FIELD(charmPicks);
    RECONCILE_RULES_FIELD(chosenCards);
    RECONCILE_RULES_FIELD(imprintedCards);
    RECONCILE_RULES_FIELD(rememberedCards);
    RECONCILE_RULES_FIELD(rememberedPlayers);
    RECONCILE_RULES_FIELD(rememberedKnown);
    RECONCILE_RULES_FIELD(rememberedMissed);
    RECONCILE_RULES_FIELD(departedMemory);
    RECONCILE_RULES_FIELD(departedStats);
    RECONCILE_RULES_FIELD(notedCards);
    RECONCILE_RULES_FIELD(castFromZone);
    RECONCILE_RULES_FIELD(castTaxOwed);
    RECONCILE_RULES_FIELD(castInOwnMainPhase);
    RECONCILE_RULES_FIELD(castOption);
    RECONCILE_RULES_FIELD(castOptionExilesOnLeave);
    RECONCILE_RULES_FIELD(castOptionLeaveReason);
    RECONCILE_RULES_FIELD(madness);
    RECONCILE_RULES_FIELD(foretoldEpoch);
    RECONCILE_RULES_FIELD(foretoldGrantedCost);
    RECONCILE_RULES_FIELD(plottedEpoch);
    RECONCILE_RULES_FIELD(faceDownBy);
    RECONCILE_RULES_FIELD(suspendCastBy);
    RECONCILE_RULES_FIELD(exiledByPlayerId);
    RECONCILE_RULES_FIELD(surveilledEpoch);
    RECONCILE_RULES_FIELD(exileInsteadOfGrave);
    RECONCILE_RULES_FIELD(spellResolved);
    RECONCILE_RULES_FIELD(enteredCastFrom);
    RECONCILE_RULES_FIELD(enteredAnnouncedCounts);
    RECONCILE_RULES_FIELD(castModes);
    RECONCILE_RULES_FIELD(castModesChosen);
    RECONCILE_RULES_FIELD(extraCostChoice);
    RECONCILE_RULES_FIELD(announcedNumber);
    RECONCILE_RULES_FIELD(announcedCounts);
    RECONCILE_RULES_FIELD(splicedCardIds);
    RECONCILE_RULES_FIELD(splicedCardNames);
    RECONCILE_RULES_FIELD(spliceChosen);
    RECONCILE_RULES_FIELD(unearthed);
    RECONCILE_RULES_FIELD(xPaid);
    RECONCILE_RULES_FIELD(costCountersRemoved);
    RECONCILE_RULES_FIELD(costRollResult);
    RECONCILE_RULES_FIELD(costRollName);
    RECONCILE_RULES_FIELD(manaSpent);
    RECONCILE_RULES_FIELD(convoked);
    RECONCILE_RULES_FIELD(convokedObjects);
    RECONCILE_RULES_FIELD(spentFrom);
    RECONCILE_RULES_FIELD(altCostPaid);
    RECONCILE_RULES_FIELD(altCostKind);
    RECONCILE_RULES_FIELD(cleaveCast);
    RECONCILE_RULES_FIELD(timesKicked);
    RECONCILE_RULES_FIELD(timesReplicated);
    RECONCILE_RULES_FIELD(timesCostRepeated);
    RECONCILE_RULES_FIELD(optionalCostPaid);
    RECONCILE_RULES_FIELD(bargained);
    RECONCILE_RULES_FIELD(teamwork);
    RECONCILE_RULES_FIELD(giftPromisedTo);
    RECONCILE_RULES_FIELD(rolledResults);
    RECONCILE_RULES_FIELD(storedDice);
    RECONCILE_RULES_FIELD(randomChoiceOffers);
    RECONCILE_RULES_FIELD(vanishedTargets);
    RECONCILE_RULES_FIELD(vanishedFacts);
    RECONCILE_RULES_FIELD(buybackPaid);
    RECONCILE_RULES_FIELD(castAs_);
    RECONCILE_RULES_FIELD(mayFlashSacrificed);
    RECONCILE_RULES_FIELD(paidSacrificed);
    RECONCILE_RULES_FIELD(paidDiscarded);
    RECONCILE_RULES_FIELD(paidExiled);
    RECONCILE_RULES_FIELD(paidRevealed);
    RECONCILE_RULES_FIELD(devoured);
    RECONCILE_RULES_FIELD(paidReturned);
    RECONCILE_RULES_FIELD(paidTapped);
    RECONCILE_RULES_FIELD(paidTappedObjects);
    RECONCILE_RULES_FIELD(paidSacrificedObjects);
    RECONCILE_RULES_FIELD(paidDiscardedObjects);
    RECONCILE_RULES_FIELD(paidExiledObjects);
    RECONCILE_RULES_FIELD(loyaltyPaidEpoch);
    RECONCILE_RULES_FIELD(loyaltyPaidCount);
    RECONCILE_RULES_FIELD(activationEpoch);
    RECONCILE_RULES_FIELD(activationCounts);
    RECONCILE_RULES_FIELD(gameActivationCounts);
    RECONCILE_RULES_FIELD(activationCountedEpoch);
    RECONCILE_RULES_FIELD(activationCounted);
    RECONCILE_RULES_FIELD(activationCountedEffectKey);
    RECONCILE_RULES_FIELD(resolving);
    RECONCILE_RULES_FIELD(phasedOut);
    RECONCILE_RULES_FIELD(phasedOutIndirectly);
    RECONCILE_RULES_FIELD(phasedOutHeld);
    RECONCILE_RULES_FIELD(doesntUntapOnce);
    RECONCILE_RULES_FIELD(exerted);
    RECONCILE_RULES_FIELD(returnAtUntap);
    RECONCILE_RULES_FIELD(renowned);
    RECONCILE_RULES_FIELD(enterHaste);
    RECONCILE_RULES_FIELD(tributePaid);
    RECONCILE_RULES_FIELD(tributeDeclined);
    RECONCILE_RULES_FIELD(saddledEpoch);
    RECONCILE_RULES_FIELD(saddlerEpoch);
    RECONCILE_RULES_FIELD(saddledMountIds);
    RECONCILE_RULES_FIELD(crewedEpoch);
    RECONCILE_RULES_FIELD(pendingCrewCount);
    RECONCILE_RULES_FIELD(suspected);
    RECONCILE_RULES_FIELD(prepared);
    RECONCILE_RULES_FIELD(solved);
    RECONCILE_RULES_FIELD(plotted);
    RECONCILE_RULES_FIELD(harnessed);
    RECONCILE_RULES_FIELD(unlockedDoors);
    RECONCILE_RULES_FIELD(zoneChanges);
    RECONCILE_RULES_FIELD(timestamp);
    RECONCILE_RULES_FIELD(defaultControllerId);
    RECONCILE_RULES_FIELD(exhausted);
    RECONCILE_RULES_FIELD(exhaustKey);
    RECONCILE_RULES_FIELD(exhaustSourceZoneChanges);
    RECONCILE_RULES_FIELD(offeredSourceZoneChanges);
    RECONCILE_RULES_FIELD(offeredSourceOnBattlefield);
    RECONCILE_RULES_FIELD(offeredSourceSerial);
    RECONCILE_RULES_FIELD(offeredChosenNumber);
    RECONCILE_RULES_FIELD(offeredSourceFacts);
    RECONCILE_RULES_FIELD(mayLookFaceDownPlayers);
#undef RECONCILE_RULES_FIELD
    return out;
}

std::optional<CardOfferState> reconcileCardOfferState(const std::optional<CardOfferState> &before,
                                                      const std::optional<CardOfferState> &after,
                                                      const std::optional<CardOfferState> &base,
                                                      const std::optional<CardOfferState> &now)
{
    if (!before || !after || !base || !now) {
        return reconcileCardField(before, after, base, now);
    }
    [[maybe_unused]] const auto &[offeredTrigger_, offeredTriggerSvar_, offeredTriggerSource_, offeredEvent_,
                                  spawnerEvent_, spawnerEventSet_, offeredQueue_, offeredOriginId_,
                                  offeredChosenPlayerId_, offeredAbility_, riderActivationIndex_,
                                  offeredActivationKinds_, offeredCantCopy_, originalHost_] = *before;
    CardOfferState out = *now;
#define RECONCILE_OFFER_FIELD(f) out.f = reconcileCardField(before->f, after->f, base->f, now->f)
    RECONCILE_OFFER_FIELD(offeredTrigger);
    RECONCILE_OFFER_FIELD(offeredTriggerSvar);
    RECONCILE_OFFER_FIELD(offeredTriggerSource);
    RECONCILE_OFFER_FIELD(offeredEvent);
    RECONCILE_OFFER_FIELD(spawnerEvent);
    RECONCILE_OFFER_FIELD(spawnerEventSet);
    RECONCILE_OFFER_FIELD(offeredQueue);
    RECONCILE_OFFER_FIELD(offeredOriginId);
    RECONCILE_OFFER_FIELD(offeredChosenPlayerId);
    RECONCILE_OFFER_FIELD(offeredAbility);
    RECONCILE_OFFER_FIELD(riderActivationIndex);
    RECONCILE_OFFER_FIELD(offeredActivationKinds);
    RECONCILE_OFFER_FIELD(offeredCantCopy);
    RECONCILE_OFFER_FIELD(originalHost);
#undef RECONCILE_OFFER_FIELD
    return out;
}

/// True when @p before and @p after differ solely in grid layout coordinates (an untouched bystander shifted when
/// another card left the battlefield).
bool onlyLayoutChanged(const Server_CardState &before, const Server_CardState &after)
{
    Server_CardState probe = before;
    probe.coord_x = after.coord_x;
    probe.coord_y = after.coord_y;
    probe.freeX = after.freeX;
    probe.freeY = after.freeY;
    return sameCard(probe, after);
}

/// Transient command queues: a step touching them is internal work, not a state the undo should keep.
template <class T> T reconcileQueueField(const T &before, const T &after, const T &base, const T &now)
{
    if (rsame(now, before)) {
        return now;
    }
    if (rsame(base, after)) {
        return before;
    }
    return now;
}

GameScalars
reconcileGame(const GameScalars &before, const GameScalars &after, const GameScalars &base, const GameScalars &now)
{
    GameScalars out = now;
    out.activePlayer = reconcileField(before.activePlayer, after.activePlayer, base.activePlayer, now.activePlayer);
    out.activePhase = reconcileField(before.activePhase, after.activePhase, base.activePhase, now.activePhase);
    out.serverUntapTurn =
        reconcileField(before.serverUntapTurn, after.serverUntapTurn, base.serverUntapTurn, now.serverUntapTurn);
    out.serverUntapKeptTapped = reconcileField(before.serverUntapKeptTapped, after.serverUntapKeptTapped,
                                               base.serverUntapKeptTapped, now.serverUntapKeptTapped);
    out.turnNumber = reconcileField(before.turnNumber, after.turnNumber, base.turnNumber, now.turnNumber);
    out.dayTime = reconcileField(before.dayTime, after.dayTime, base.dayTime, now.dayTime);
    out.enduringStory =
        reconcileField(before.enduringStory, after.enduringStory, base.enduringStory, now.enduringStory);
    out.enduringStoryTracked = reconcileField(before.enduringStoryTracked, after.enduringStoryTracked,
                                              base.enduringStoryTracked, now.enduringStoryTracked);
    out.startingPlayerId =
        reconcileField(before.startingPlayerId, after.startingPlayerId, base.startingPlayerId, now.startingPlayerId);
    out.pregameStartingPlayerId = reconcileField(before.pregameStartingPlayerId, after.pregameStartingPlayerId,
                                                 base.pregameStartingPlayerId, now.pregameStartingPlayerId);
    out.turnsTaken = reconcileField(before.turnsTaken, after.turnsTaken, base.turnsTaken, now.turnsTaken);
    out.rolledFirstPlayer = reconcileField(before.rolledFirstPlayer, after.rolledFirstPlayer, base.rolledFirstPlayer,
                                           now.rolledFirstPlayer);
    out.turnOrderReversed = reconcileField(before.turnOrderReversed, after.turnOrderReversed, base.turnOrderReversed,
                                           now.turnOrderReversed);
    out.pendingTriggerEvents = reconcileQueueField(before.pendingTriggerEvents, after.pendingTriggerEvents,
                                                   base.pendingTriggerEvents, now.pendingTriggerEvents);
    out.staticOfferQueue = reconcileQueueField(before.staticOfferQueue, after.staticOfferQueue, base.staticOfferQueue,
                                               now.staticOfferQueue);
    return out;
}
} // namespace

bool GameStateDelta::reconcile(Server_Game *game,
                               QString *reason,
                               const GameStateSnapshot *beforeSteps,
                               bool *changed) const
{
    if (changed) {
        *changed = false;
    }
    const GameStateSnapshot now = GameStateSnapshot::capture(game);
    const GameStateSnapshot &base = beforeSteps ? *beforeSteps : now;
    std::optional<PendingResolve> openPrompt;
    if (const PendingResolve *open = game->getPendingResolve()) {
        openPrompt = *open;
    }
    const QSet<Server_Card *> live = liveCards(game);
    const QList<Server_Card *> noRetire;
    const CardsMadeAgain madeAgain(game, live, noRetire);
    QHash<Server_Card *, Server_Card *> madeAgainByOld;
    GameStateDelta remaining;
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        const auto cur = now.cards.constFind(it.key());
        if (cur == now.cards.constEnd()) {
            // A hand-written undo step may have recreated a destroyed token under the same serial. Like a card moved
            // back by a step (below), the recreated object is authoritative (it may carry a new id when the old one
            // was taken, or a different ownerPlayerId after a give/steal).
            if (Server_Card *again = madeAgain.current(it.key(), it.value().zone)) {
                madeAgainByOld.insert(it.key(), again);
                continue;
            }
            remaining.cards.insert(it.key(), it.value());
            continue;
        }
        const auto after = cardsAfter.constFind(it.key());
        const auto baseCard = base.cards.constFind(it.key());
        if (after == cardsAfter.constEnd() || baseCard == base.cards.constEnd()) {
            if (!sameCard(it.value(), cur.value())) {
                remaining.cards.insert(it.key(), it.value());
            }
            continue;
        }
        // A step that moved the card back has already restored it as its move left it (the move resets transient
        // per-zone fields such as attacking or hostLeftBattlefield); that restored card is authoritative.
        if (!same(cur.value().zone, baseCard.value().zone)) {
            // Back where the record found it, it is the object it was then (CR 400.7 is about moves in the game, not
            // undone ones): what the delta puts back (an "exiled with" record) names it by that zone change count.
            if (same(cur.value().zone, it.value().zone) &&
                !same(cur.value().rules.zoneChanges, it.value().rules.zoneChanges)) {
                Server_CardState back = cur.value();
                back.rules.zoneChanges = it.value().rules.zoneChanges;
                remaining.cards.insert(it.key(), back);
            }
            continue;
        }
        // A later zone change made the card a new object (CR 400.7): the record's changes were to the old one.
        // Skip untouched bystanders whose only diff was grid layout (e.g. coord_x shifting when another card left);
        // otherwise refuse cleanly instead of silently skipping the card (docs/undo-authority.md).
        if (!same(baseCard.value().rules.zoneChanges, after.value().rules.zoneChanges)) {
            if (onlyLayoutChanged(it.value(), after.value())) {
                continue;
            }
            if (reason) {
                const QString name = !cur.value().facedown ? cur.value().cardRef.name : QStringLiteral("a card");
                *reason = QStringLiteral("%1 has moved since this resolve; undo what moved it first").arg(name);
            }
            return false;
        }
        Server_CardState target = cur.value();
#define SERVER_CARD_STATE_RECONCILE(type, name)                                                                        \
    target.name = reconcileCardField(it.value().name, after.value().name, baseCard.value().name, cur.value().name);
        SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_RECONCILE)
#undef SERVER_CARD_STATE_RECONCILE
        // Reconcile CardOfferState and CardRulesState field-by-field so a hand-written step changing one field does
        // not drop rollback of unrelated fields in the same struct.
        target.offer_ = reconcileCardOfferState(it.value().offer_, after.value().offer_, baseCard.value().offer_,
                                                cur.value().offer_);
        target.rules =
            reconcileCardRulesState(it.value().rules, after.value().rules, baseCard.value().rules, cur.value().rules);
        // An empty P/T in the before-state only means it was not worked out yet: a card still on the battlefield
        // keeps its number here, and the command's statics pass puts back the printed one.
        if (it.value().ptString.isEmpty() && !cur.value().ptString.isEmpty()) {
            target.ptString = cur.value().ptString;
        }
        if (it.value().basePT.isEmpty() && !cur.value().basePT.isEmpty()) {
            target.basePT = cur.value().basePT;
        }
        // A card kept on a different zone (e.g. a controller change during a paused resolve) keeps that zone's coords.
        if (target.zone != it.value().zone && target.zone == cur.value().zone) {
            target.coord_x = cur.value().coord_x;
            target.coord_y = cur.value().coord_y;
            target.freeX = cur.value().freeX;
            target.freeY = cur.value().freeY;
        }
        if (!sameCard(target, cur.value())) {
            remaining.cards.insert(it.key(), target);
        }
    }
    const auto resolveMadeAgain = [&](Server_Card *card) -> Server_Card * {
        if (!card) {
            return nullptr;
        }
        if (auto cached = madeAgainByOld.constFind(card); cached != madeAgainByOld.constEnd()) {
            return cached.value();
        }
        if (Server_Card *again = madeAgain.current(card, nullptr)) {
            if (again != card) {
                madeAgainByOld.insert(card, again);
            }
            return again;
        }
        return card;
    };
    QSet<Server_Card *> remainingAdded;
    for (const QPointer<Server_Card> &addedCard : added) {
        // A token added by this record may have been resolved/removed and recreated by an undo (e.g. a reflexive
        // trigger token), leaving the original pointer parked and a replacement carrying the same serial in now.cards.
        Server_Card *card = resolveMadeAgain(addedCard.data());
        if (card && now.cards.contains(card) && !remainingAdded.contains(card)) {
            remaining.added.append(card);
            remainingAdded.insert(card);
        }
    }
    // Weak pointers in added drop once an unparked token leaves; match recreated tokens by their adopted serial too.
    if (!addedSerials.isEmpty()) {
        for (auto it = now.cards.constBegin(); it != now.cards.constEnd(); ++it) {
            Server_Card *card = it.key();
            if (it.value().destroyOnZoneChange && addedSerials.contains(card->getSerial()) &&
                !remainingAdded.contains(card)) {
                remaining.added.append(card);
                remainingAdded.insert(card);
            }
        }
    }
    for (auto it = zones.constBegin(); it != zones.constEnd(); ++it) {
        const auto cur = now.zones.constFind(it.key());
        if (cur == now.zones.constEnd()) {
            remaining.zones.insert(it.key(), it.value());
            continue;
        }
        CardZoneState target = it.value();
        const Server_AbstractPlayer *zoneOwner = game->getPlayers().value(it.key().first, nullptr);
        const Server_CardZone *liveZone = zoneOwner ? zoneOwner->getZones().value(it.key().second, nullptr) : nullptr;
        const auto goesInThisZone = [&](Server_Card *card) {
            const auto rem = remaining.cards.constFind(card);
            return rem != remaining.cards.cend() && liveZone && rem.value().zone == liveZone;
        };
        QList<Server_Card *> cards;
        QList<const Server_CardState *> restoredMissing;
        QSet<quintptr> missingTokenSerials;
        for (Server_Card *card : target.cards) {
            Server_Card *resolved = resolveMadeAgain(card);
            if (cur.value().cards.contains(resolved)) {
                if (!remaining.cards.contains(resolved) || goesInThisZone(resolved)) {
                    if (!cards.contains(resolved)) {
                        cards.append(resolved);
                    }
                }
            } else if (goesInThisZone(card)) {
                if (!cards.contains(card)) {
                    cards.append(card);
                }
                restoredMissing.append(&remaining.cards[card]);
                if (remaining.cards[card].destroyOnZoneChange && card->getSerial() != 0) {
                    missingTokenSerials.insert(card->getSerial());
                }
            }
        }
        for (Server_Card *card : cur.value().cards) {
            if (cards.contains(card) || (remaining.cards.contains(card) && !goesInThisZone(card))) {
                continue;
            }
            const auto curState = now.cards.constFind(card);
            // The serial finds a token made again for one of them whatever its owner or id is now.
            const bool replaced =
                (card->getDestroyOnZoneChange() && missingTokenSerials.contains(card->getSerial())) ||
                (curState != now.cards.constEnd() &&
                 std::any_of(restoredMissing.cbegin(), restoredMissing.cend(), [&](const Server_CardState *before) {
                     return before->id == curState.value().id &&
                            before->ownerPlayerId == curState.value().ownerPlayerId && before->destroyOnZoneChange &&
                            curState.value().destroyOnZoneChange &&
                            before->cardRef.name == curState.value().cardRef.name;
                 }));
            const bool recordAdded = remainingAdded.contains(card);
            if (!replaced && !recordAdded) {
                cards.append(card); // a card that arrived after the record stays; one the record added does not
            }
        }
        target.cards = cards;
        for (auto row = target.coordinateMap.begin(); row != target.coordinateMap.end(); ++row) {
            for (auto card = row.value().begin(); card != row.value().end();) {
                Server_Card *resolved = resolveMadeAgain(card.value());
                if (cards.contains(resolved)) {
                    card.value() = resolved;
                    ++card;
                } else {
                    card = row.value().erase(card);
                }
            }
        }
        if (!(target == cur.value())) {
            remaining.zones.insert(it.key(), target);
        }
    }
    const QSet<Server_Card *> noRetireSet;
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        const auto curIt = now.players.constFind(it.key());
        if (curIt == now.players.constEnd()) {
            if (reason) {
                *reason = QStringLiteral("player %1 is no longer in the game").arg(it.key());
            }
            return false;
        }
        const PlayerState &cur = curIt.value();
        const PlayerDelta &before = it.value();
        PlayerDelta pd;
        if (before.ap) {
            AbstractPlayerScalars ap = *before.ap;
            ap.nextCardId = qMax(ap.nextCardId, maxLiveCardId(game, it.key(), noRetireSet) + 1);
            if (!(cur.ap == ap)) {
                pd.ap = ap;
            }
        }
        if (before.arrows && !same(cur.arrows, *before.arrows)) {
            // @p card is the one the arrow named, @p current the same card now.
            const auto placeStillHere = [&](const Server_Card *card, const Server_Card *current) {
                if (!current) {
                    return true;
                }
                if (now.cards.constFind(const_cast<Server_Card *>(current)) == now.cards.constEnd()) {
                    return false; // the card it named is gone
                }
                const auto place = this->places.constFind(card);
                if (place == this->places.constEnd()) {
                    return true;
                }
                if (const auto restoredZone = remaining.zones.constFind(place.value());
                    restoredZone != remaining.zones.constEnd()) {
                    return restoredZone.value().cards.contains(const_cast<Server_Card *>(current));
                }
                const Server_AbstractPlayer *owner = game->getPlayers().value(place.value().first, nullptr);
                const Server_CardZone *zone = owner ? owner->getZones().value(place.value().second, nullptr) : nullptr;
                return zone && current->getZone() == zone;
            };
            bool stale = false;
            QList<ArrowValue> arrows = *before.arrows;
            for (ArrowValue &arrow : arrows) {
                // A token (a spell copy too) that a hand-written step made again is another object now. Its
                // arrow goes to or from that one; taking it for gone would leave the player's whole list as it is.
                Server_Card *start = arrow.startCard ? resolveMadeAgain(arrow.startCard) : nullptr;
                Server_Card *target = arrow.targetCard ? resolveMadeAgain(arrow.targetCard) : nullptr;
                if (!placeStillHere(arrow.startCard, start) || !placeStillHere(arrow.targetCard, target)) {
                    stale = true;
                    break;
                }
                arrow.startCard = start;
                if (target) {
                    arrow.targetCard = target;
                    arrow.targetItem = target;
                }
            }
            if (stale) {
                if (reason) {
                    *reason = QStringLiteral(
                        "a card named by an arrow has moved since this resolve; undo what moved it first");
                }
                return false;
            }
            if (!same(cur.arrows, arrows)) {
                pd.arrows = arrows;
            }
        }
        if (before.ps && !(cur.ps == *before.ps)) {
            pd.ps = before.ps;
        }
        const Server_Player *livePlayer = qobject_cast<Server_Player *>(game->getPlayers().value(it.key(), nullptr));
        const PlayerState *basePlayer = &cur;
        if (const auto baseIt = base.players.constFind(it.key()); baseIt != base.players.constEnd()) {
            basePlayer = &baseIt.value();
        }
        if (before.mana) {
            ManaState target = *before.mana;
            if (before.manaAfter && basePlayer->isPlayer) {
                target = mergeManaState(*before.mana, *before.manaAfter, basePlayer->mana);
            }
            if (!(cur.mana == target)) {
                pd.mana = target;
            }
        }
        if (before.counters) {
            const auto nowCounter = [&cur](int id) -> std::optional<int> {
                const auto value = std::find_if(cur.counters.cbegin(), cur.counters.cend(),
                                                [id](const CounterValue &each) { return each.id == id; });
                return value == cur.counters.cend() ? std::nullopt : std::optional<int>(value->count);
            };
            if (!before.countersAfter && !before.countersAfterAll) {
                if (!same(cur.counters, *before.counters)) {
                    pd.counters = before.counters;
                }
            } else {
                QMap<int, CounterValue> desired;
                for (const CounterValue &value : basePlayer->counters) {
                    desired.insert(value.id, value);
                }
                QHash<int, CounterValue> beforeById;
                for (const CounterValue &value : *before.counters) {
                    beforeById.insert(value.id, value);
                }
                QSet<int> newIds;
                if (before.countersAfter) {
                    for (const CounterValue &prior : *before.counters) {
                        const auto after = before.countersAfter->constFind(prior.id);
                        if (after == before.countersAfter->constEnd()) {
                            desired.insert(prior.id, prior); // removed by the record
                            continue;
                        }
                        const auto baseValue = desired.constFind(prior.id);
                        if (baseValue == desired.constEnd()) {
                            desired.insert(prior.id, prior);
                            continue;
                        }
                        CounterValue value = prior;
                        const int baseCount = baseValue.value().count;
                        const std::optional<int> nowCount = nowCounter(prior.id);
                        value.count = nowCount && *nowCount != baseCount
                                          ? *nowCount
                                          : counterTarget(livePlayer, prior, after.value(), baseCount);
                        desired.insert(prior.id, value);
                    }
                    for (auto after = before.countersAfter->constBegin(); after != before.countersAfter->constEnd();
                         ++after) {
                        if (!beforeById.contains(after.key())) {
                            newIds.insert(after.key());
                        }
                    }
                } else {
                    for (const CounterValue &prior : *before.counters) {
                        const auto after = before.countersAfterAll->constFind(prior.id);
                        if (after == before.countersAfterAll->constEnd()) {
                            desired.insert(prior.id, prior); // removed by the record
                            continue;
                        }
                        const auto baseValue = desired.constFind(prior.id);
                        if (baseValue == desired.constEnd()) {
                            desired.insert(prior.id, prior);
                            continue;
                        }
                        CounterValue value = prior;
                        const int baseCount = baseValue.value().count;
                        const std::optional<int> nowCount = nowCounter(prior.id);
                        value.count = nowCount && *nowCount != baseCount
                                          ? *nowCount
                                          : counterTarget(livePlayer, prior, after.value(), baseCount);
                        desired.insert(prior.id, value);
                    }
                    for (auto after = before.countersAfterAll->constBegin();
                         after != before.countersAfterAll->constEnd(); ++after) {
                        if (!beforeById.contains(after.key())) {
                            newIds.insert(after.key());
                        }
                    }
                }
                for (int id : newIds) {
                    const auto nowValue = std::find_if(cur.counters.cbegin(), cur.counters.cend(),
                                                       [id](const CounterValue &value) { return value.id == id; });
                    if (nowValue == cur.counters.cend()) {
                        desired.remove(id);
                        continue;
                    }
                    const auto baseIt = std::find_if(basePlayer->counters.cbegin(), basePlayer->counters.cend(),
                                                     [id](const CounterValue &value) { return value.id == id; });
                    const int afterCount = before.countersAfter ? before.countersAfter->value(id, 0)
                                                                : before.countersAfterAll->value(id, 0);
                    // A counter the record added goes while it still stands as the record left it, or a hand-written
                    // step emptied it (the player had no such counter before). A later change keeps what it left.
                    if (baseIt != basePlayer->counters.cend() && baseIt->count == afterCount &&
                        (nowValue->count == afterCount || nowValue->count == 0)) {
                        desired.remove(id);
                    } else {
                        desired.insert(id, *nowValue);
                    }
                }
                const QList<CounterValue> desiredList = desired.values();
                if (!same(cur.counters, desiredList)) {
                    pd.counters = desiredList;
                }
            }
        }
        if (!pd.isEmpty()) {
            remaining.players.insert(it.key(), pd);
        }
    }
    if (this->game && !(*this->game == now.game)) {
        if (gameAfter) {
            const GameScalars target = reconcileGame(*this->game, *gameAfter, base.game, now.game);
            if (!(target == now.game)) {
                remaining.game = target;
            }
        } else {
            remaining.game = this->game;
        }
    }
    if (rules) {
        if (rulesAfter && now.rules) {
            remaining.rules = reconcileRuleGroups(*rules, *rulesAfter, *base.rules, *now.rules);
        } else {
            remaining.rules = now.rules ? remainingRuleGroups(*rules, now) : rules;
        }
    }
    if (remaining.isEmpty()) {
        return true;
    }
    const bool visibleChange = !remaining.cards.isEmpty() || !remaining.added.isEmpty() || !remaining.zones.isEmpty() ||
                               !remaining.players.isEmpty() || remaining.game.has_value();
    remaining.places = places;
    for (auto it = now.zones.constBegin(); it != now.zones.constEnd(); ++it) {
        for (Server_Card *card : it.value().cards) {
            remaining.placesAfter.insert(card, it.key());
        }
    }
    QList<Server_Card *> toRetire;
    for (const QPointer<Server_Card> &addedCard : std::as_const(remaining.added)) {
        Server_Card *card = addedCard.data();
        if (card && !toRetire.contains(card)) {
            toRetire.append(card);
        }
    }
    QString failure;
    if (!writeBack(game, remaining.cards, remaining.zones, remaining.players, &remaining, toRetire, &failure,
                   /*checkMoved=*/false)) {
        if (reason) {
            *reason = failure.isEmpty() ? QStringLiteral("the game state could not be put back") : failure;
        }
        return false;
    }
    if (remaining.game) {
        restoreGameScalars(game, *remaining.game);
    }
    if (remaining.rules) {
        restoreRules(game, *remaining.rules);
        // A prompt waiting now belongs to the open command (undo while paused): reconcile must not clear it, or
        // closePrompt would return without closing it for the clients or finishing the paused resolve.
        if (openPrompt) {
            RulesAccess::rulesOf(*game).pendingResolve = openPrompt;
        }
    }
    if (changed) {
        *changed = visibleChange;
    }
    return true;
}

} // namespace gamestate

// ---- SnapshotRegistry
// -------------------------------------------------------------------------------------------------

SnapshotRegistry::SnapshotRegistry(QObject *parent) : QObject(parent)
{
}

SnapshotRegistry::~SnapshotRegistry()
{
    qDeleteAll(parkedCards);
}

void SnapshotRegistry::hold(const void *owner, const QSet<const Server_Card *> &cards)
{
    holds.insert(owner, cards);
}

void SnapshotRegistry::release(const void *owner)
{
    holds.remove(owner);
    for (auto it = parkedCards.begin(); it != parkedCards.end();) {
        if (isReferenced(*it)) {
            ++it;
        } else {
            delete *it;
            it = parkedCards.erase(it);
        }
    }
}

bool SnapshotRegistry::isReferenced(const Server_Card *card) const
{
    for (auto it = holds.constBegin(); it != holds.constEnd(); ++it) {
        if (it.value().contains(card)) {
            return true;
        }
    }
    return false;
}

void SnapshotRegistry::retire(Server_Card *card, bool neighboursLive)
{
    // ~Server_Card deletes the card stashed behind it, bypassing the holds. Take the stash out and retire it on its
    // own, so a stash a held snapshot names is parked rather than freed, and a parked card never owns a stash that
    // release() would free with it. Restoring the parked card puts the stash pointer back (restoreAll).
    if (Server_Card *stash = card->takeStashedCard()) {
        retire(stash, false);
    }
    // The same for the cards merged into it, which ~Server_Card would free too.
    const QList<Server_Card *> mergedInto = card->takeMergedCards();
    for (Server_Card *merged : mergedInto) {
        retire(merged, false);
    }
    if (isReferenced(card)) {
        gamestate::Access::unlink(card, neighboursLive);
        parkedCards.insert(card);
        return;
    }
    if (!neighboursLive) {
        gamestate::Access::unlink(card, false);
    }
    card->deleteLater();
}

void SnapshotRegistry::retire(Server_Game *game, Server_Card *card)
{
    if (SnapshotRegistry *registry = game ? game->findSnapshotRegistry() : nullptr) {
        registry->retire(card, true);
    } else {
        card->deleteLater();
    }
}

void SnapshotRegistry::unpark(Server_Card *card)
{
    parkedCards.remove(card);
}
