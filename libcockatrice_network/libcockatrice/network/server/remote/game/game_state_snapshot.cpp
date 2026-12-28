#include "game_state_snapshot.h"

#include "game_state_rules.h"
#include "game_state_same.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_game.h"

#include <QDebug>
#include <algorithm>
#include <libcockatrice/utility/zone_names.h>
#include <limits>

// ---- Server_Card: whole-card capture and restore ---------------------------------------------------------------

Server_CardState Server_Card::captureAll() const
{
    Server_CardState state;
#define SERVER_CARD_STATE_CAPTURE(type, name) state.name = name;
    SERVER_CARD_STATE_FIELDS(SERVER_CARD_STATE_CAPTURE)
#undef SERVER_CARD_STATE_CAPTURE
    return state;
}

void Server_Card::restoreAll(const Server_CardState &state)
{
#define SERVER_CARD_STATE_RESTORE(type, name) name = state.name;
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
           a.originalHost == b.originalHost;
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
    return same(cards, other.cards) && same(coordinateMap, other.coordinateMap) &&
           same(freePilesMap, other.freePilesMap) && same(freeSpaceMap, other.freeSpaceMap) &&
           cardsBeingLookedAt == other.cardsBeingLookedAt &&
           playersWithWritePermission == other.playersWithWritePermission &&
           alwaysRevealTopCard == other.alwaysRevealTopCard && alwaysLookAtTopCard == other.alwaysLookAtTopCard &&
           staticRevealTopCard == other.staticRevealTopCard && staticLookAtTopCard == other.staticLookAtTopCard;
}

bool ArrowValue::operator==(const ArrowValue &other) const
{
    return id == other.id && startCard == other.startCard && targetItem == other.targetItem &&
           same(arrowColor, other.arrowColor) && phaseCreated == other.phaseCreated &&
           phaseDeleted == other.phaseDeleted && legality == other.legality;
}

bool CounterValue::operator==(const CounterValue &other) const
{
    return id == other.id && name == other.name && same(counterColor, other.counterColor) && radius == other.radius &&
           count == other.count;
}

bool AbstractPlayerScalars::operator==(const AbstractPlayerScalars &other) const
{
    return nextCardId == other.nextCardId && same(nextTokenMark, other.nextTokenMark) &&
           nextTokenId == other.nextTokenId && releasedOfferIds == other.releasedOfferIds &&
           freeformBattlefield == other.freeformBattlefield && crossOwnerMoves == other.crossOwnerMoves &&
           restoringSpell == other.restoringSpell && same(borrowedCasts, other.borrowedCasts);
}

bool PlayerScalars::operator==(const PlayerScalars &other) const
{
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
    return actionsRecorded == other.actionsRecorded && history.size() == other.history.size() &&
           same(restricted, other.restricted) && persistent == other.persistent && combat == other.combat &&
           companionActionUsed == other.companionActionUsed;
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
    if (!zone.has_coords || !card) {
        return;
    }
    int x = card->getX();
    int y = card->getY();
    if (y < 0) {
        y = 0;
    }
    const QMap<int, Server_Card *> &row = zone.coordinateMap.value(y);
    if (x < 0 || row.contains(x)) {
        x = zone.getFreeGridColumn(x, y, card->getName(), true);
        if (x < 0) {
            x = 0;
            while (row.contains(x) || zone.coordinateMap.value(y).contains(x)) {
                x += 3;
            }
        }
    }
    card->setCoords(x, y);
    zone.insertCardIntoCoordMap(card, x, y);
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
    state.ap.releasedOfferIds = player.releasedOfferIds;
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
    player.releasedOfferIds = state.releasedOfferIds;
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

void Access::restoreMana(Server_Player &p, const ManaState &state, std::optional<int> actionsAfter)
{
    if (!actionsAfter) {
        p.manaHistory = state.history;
        p.manaActionsRecorded = state.actionsRecorded;
        p.restrictedLots = state.restricted;
        p.persistentMana = state.persistent;
        p.combatMana = state.combat;
        p.companionActionUsed = state.companionActionUsed;
        return;
    }
    // Per item: remove the entry's own actions and put back any it dropped, but keep newer actions made since.
    QList<ManaRecord> newer;
    for (const ManaRecord &record : std::as_const(p.manaHistory)) {
        if (record.serial > *actionsAfter) {
            newer.append(record);
        }
    }
    QList<ManaRecord> history = state.history;
    for (const ManaRecord &record : std::as_const(newer)) {
        history.append(record);
    }
    p.manaHistory = history;
    if (newer.isEmpty()) {
        p.manaActionsRecorded = state.actionsRecorded;
    } else {
        p.manaActionsRecorded = std::max(p.manaActionsRecorded, *actionsAfter);
    }
    p.restrictedLots = state.restricted;
    p.persistentMana = state.persistent;
    p.combatMana = state.combat;
    p.companionActionUsed = state.companionActionUsed;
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
    /// @p card itself while it is in play, else the token made again for it in @p zone, where @p card was: ids are the
    /// player's own, so another player can have an equal token under the same id. Null when there is neither.
    Server_Card *current(Server_Card *card, const Server_CardZone *zone) const
    {
        if (live.contains(card)) {
            return card;
        }
        if (!zone || !game->snapshotRegistry().isParked(card) || !card->getDestroyOnZoneChange()) {
            return nullptr;
        }
        for (Server_Card *other : zone->getCards()) {
            if (other->getId() == card->getId() && other->getDestroyOnZoneChange() &&
                other->getName() == card->getName() && !leaving.contains(other)) {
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
/// its destructor (#3683, #3686, #3688). So an entry is undone only while every card it names is where it left it.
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

/// Writes the given before-values back in place. Validates first: nothing changes unless every card, zone and player
/// is there to write to. @p entry is null when a whole snapshot is restored, which names every card itself.
bool writeBack(Server_Game *game,
               const QHash<Server_Card *, Server_CardState> &changed,
               QMap<ZoneKey, CardZoneState> zones,
               QMap<int, PlayerDelta> players,
               const GameStateDelta *entry,
               QList<Server_Card *> toRetire,
               QString *why)
{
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
        // #3671: what a token was before goes to the one in its place now.
        Server_Card *again = it.value().zone ? madeAgain.current(it.key(), it.value().zone) : nullptr;
        Server_Card *card = again ? again : it.key();
        if (entry && places.zoneOf(card) != places.zoneAt(entry->placesAfter.value(it.key(), NO_PLACE))) {
            return movedSince(card, QStringLiteral("has moved since this entry"));
        }
        cards.insert(card, it.value());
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
    // #3674: the zones, attachments and arrows name cards too, and those may be gone.
    const auto nowOf = [&](Server_Card *card, const Server_CardZone *zone) {
        return cards.contains(card) ? card : madeAgain.current(card, zone);
    };
    for (auto it = zones.begin(); it != zones.end(); ++it) {
        const Server_CardZone *zone = all.value(it.key().first)->getZones().value(it.key().second);
        for (Server_Card *&card : it.value().cards) {
            card = nowOf(card, zone);
            if (!card) {
                return refuse(QStringLiteral("a card that was in zone %1 is gone").arg(it.key().second));
            }
        }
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
    if (entry) {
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
            QSet<Server_Card *> activeBeforeSet;
            for (Server_Card *card : beforeCards) {
                if (currentSet.contains(card) || entryRemoved.contains(card)) {
                    activeBefore.append(card);
                    activeBeforeSet.insert(card);
                }
            }
            QList<QList<Server_Card *>> newerAtGap(activeBefore.size() + 1);
            int seenBefore = 0;
            for (Server_Card *card : withoutAdded) {
                if (activeBeforeSet.contains(card)) {
                    ++seenBefore;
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
            for (const StackRef &ref : game->getStackOrder()) {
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
                if (record.kind == ManaRecord::PayCost && movedOntoStack.value(it.key()).contains(record.cardId)) {
                    // The payment for the spell this entry put on the stack is the payment undoEntryWithPayments
                    // handles; a stuck one is deliberately left behind instead of blocking the cast's undo.
                    continue;
                }
                if (movedCardIds.value(it.key()).contains(record.cardId)) {
                    return refuse(QStringLiteral("%1 was moved by this entry, but mana was made or spent on it since; "
                                                 "undo the mana for %1 first")
                                      .arg(record.cardName.isEmpty() ? QStringLiteral("a card") : record.cardName));
                }
            }
        }
    }
    if (entry) {
        for (Server_Card *card : toRetire) {
            const Server_CardZone *zone = places.zoneOf(card);
            if (!zone || !places.restoredContains(zone)) {
                return refuse(QStringLiteral("%1 is in a zone that is not restored").arg(cardName(card)));
            }
        }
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
        const bool perItem = entry && it.key().second != ZoneNames::DECK;
        if (perItem) {
            const QList<Server_Card *> finalCards = finalZoneCards.value(it.key());
            Access::setZoneCards(*zone, finalCards);
        }
        // A card that didn't change itself can have left and come back to another place on the grid (Undo mana).
        for (auto row = it.value().coordinateMap.constBegin(); row != it.value().coordinateMap.constEnd(); ++row) {
            for (auto place = row.value().constBegin(); place != row.value().constEnd(); ++place) {
                place.value()->setCoords(place.key(), row.key());
            }
        }
        if (perItem && zone->hasCoords()) {
            QSet<Server_Card *> beforeSet;
            for (Server_Card *card : it.value().cards) {
                beforeSet.insert(card);
            }
            for (Server_Card *card : finalZoneCards.value(it.key())) {
                if (!beforeSet.contains(card)) {
                    // A card kept from a later action gets its grid place back, or a free one.
                    Access::placeKeptGridCard(*zone, card);
                }
            }
        }
    }
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        Server_AbstractPlayer *player = all.value(it.key());
        const PlayerDelta &delta = it.value();
        if (delta.ap) {
            Access::restoreScalars(*player, *delta.ap);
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
                Access::restoreMana(*p, *delta.mana, entry ? delta.manaActionsAfter : std::nullopt);
            }
        }
    }
    // A card being retired may still hold a card stashed behind it. That stash is either back in play now (it is
    // in the state just written) or itself in toRetire (liveCards follows the stash chain), so it is never the
    // retired card's to delete: let go of it first, or ~Server_Card would free it (#2143).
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
        }
    }
    for (auto it = after.cards.constBegin(); it != after.cards.constEnd(); ++it) {
        if (!before.cards.contains(it.key())) {
            delta.added.append(it.key());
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
            pd.manaActionsAfter = b.isPlayer ? b.mana.actionsRecorded : 0;
        }
        if (a.isPlayer && (!b.isPlayer || !same(a.counters, b.counters))) {
            pd.counters = a.counters;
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
    // Where the cards it names were: undoing it is only right while they are still there (#3674, #3683).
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
        for (const Server_Card *card : std::as_const(delta.added)) {
            noteAfter(card);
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
    }
    if (before.rules && after.rules) {
        const bool turnMoved = before.game.turnNumber != after.game.turnNumber ||
                               before.game.activePlayer != after.game.activePlayer ||
                               before.game.activePhase != after.game.activePhase;
        delta.rules = diffRules(*before.rules, *after.rules, turnMoved);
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
    for (const Server_Card *card : added) {
        out.insert(card);
    }
    for (auto it = cards.constBegin(); it != cards.constEnd(); ++it) {
        out.insert(it.key());
        // apply() points the card back at its stash, so the stash must be kept alive too, even when it is unchanged
        // and so not a key here (#2143).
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
    // again by a later undo, before this delta is applied (#3674).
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

bool GameStateDelta::apply(Server_Game *game, QString *why) const
{
    const QSet<Server_Card *> live = liveCards(game);
    // #3668: a token that is gone may have been made again by an earlier undo.
    const QList<Server_Card *> none;
    const CardsMadeAgain madeAgain(game, live, none);
    QList<Server_Card *> toRetire;
    for (Server_Card *card : added) {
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
    // release() would free with it (#2143). Restoring the parked card puts the stash pointer back (restoreAll).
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
