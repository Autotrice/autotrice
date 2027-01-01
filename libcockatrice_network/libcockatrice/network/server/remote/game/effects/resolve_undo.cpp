#include "../effect_support_offer_lifecycle.h"
#include "resolve_internal.h"

#include <libcockatrice/protocol/pb/command_set_designation.pb.h>

using namespace resolveinternal;

QString CardEffectResolver::checkCounterStep(Server_Game *game, const ResolveUndoStep &step)
{
    Server_Player *p = findLivePlayer(game, step.playerId);
    if (!p) {
        return QStringLiteral("an affected player is no longer in the game");
    }
    if (!p->getCounters().contains(step.counterId)) {
        return QStringLiteral("a counter of %1 is gone").arg(p->getPlayerName());
    }
    return {};
}

void CardEffectResolver::undoCounterStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
{
    if (Server_Player *p = findLivePlayer(game, step.playerId)) {
        p->changeCounter(step.counterId, -step.delta, ges, !step.noLifeMirror);
    }
}

namespace
{

/// A card moved twice in one resolve (a remembered card: milled then exiled, exiled then returned) gets a new id at
/// each move. The later move records the id the card had before it ("fromId", in its "origin" zone); undoing it in
/// reverse order puts the card back under a new id, so the earlier step is checked as restored and then pointed at
/// the id the card has by then.
using CardIdKey = QString; ///< "player|zone|id": whose zone it is, zone name, card id

CardIdKey cardKey(int playerId, const QString &zone, int id)
{
    return QStringLiteral("%1|%2|%3").arg(playerId).arg(zone).arg(id);
}

bool movesRememberedCard(const ResolveUndoStep &step)
{
    return step.kind == ResolveUndoStep::Handler && step.data.contains(QStringLiteral("fromId"));
}

/// Whose zone a move step took its card from (CAST-OTHERS: not always the mover's).
int originPlayerOf(const ResolveUndoStep &step)
{
    return step.data.value(QStringLiteral("originPlayer"), step.playerId).toInt();
}

CardIdKey restoredKeyOf(const ResolveUndoStep &step)
{
    return cardKey(originPlayerOf(step), step.data.value(QStringLiteral("origin")).toString(),
                   step.data.value(QStringLiteral("fromId")).toInt());
}

QString snapZone(const ResolveSnapshotCard &snap)
{
    return snap.destinationZone.isEmpty() ? QString::fromLatin1(ZoneNames::GRAVE) : snap.destinationZone;
}

/// The step without the cards a later step puts back first; false when nothing is left to check.
bool withoutRestored(ResolveUndoStep &step, const QSet<CardIdKey> &restored)
{
    if (restored.isEmpty()) {
        return true;
    }
    switch (step.kind) {
        case ResolveUndoStep::Mill:
        case ResolveUndoStep::MillExile: {
            QList<int> kept;
            for (int id : step.milledCardIds) {
                if (!restored.contains(cardKey(step.playerId, milledZone(step), id))) {
                    kept.append(id);
                }
            }
            const bool any = kept.size() != step.milledCardIds.size();
            step.milledCardIds = kept;
            return !any || !kept.isEmpty();
        }
        case ResolveUndoStep::LeaveBattlefield: {
            QList<ResolveSnapshotCard> kept;
            for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
                if (snap.wasToken || !restored.contains(cardKey(snap.ownerId, snapZone(snap), snap.movedCardId))) {
                    kept.append(snap);
                }
            }
            const bool any = kept.size() != step.leftBattlefield.size();
            step.leftBattlefield = kept;
            return !any || !kept.isEmpty();
        }
        case ResolveUndoStep::Draw: {
            QList<int> kept; // PROMPT-AFTER: a drawn card a later link moved on is put back in hand first
            for (int id : step.drawnCardIds) {
                if (!restored.contains(cardKey(step.playerId, QString::fromLatin1(ZoneNames::HAND), id))) {
                    kept.append(id);
                }
            }
            const bool any = kept.size() != step.drawnCardIds.size();
            step.drawnCardIds = kept;
            return !any || !kept.isEmpty();
        }
        case ResolveUndoStep::Handler: {
            // A Dig's exiled cards that a later Play cast are put back in exile before the Dig is undone.
            if (step.data.contains(QStringLiteral("exile"))) {
                QVariantList kept;
                for (const QVariant &id : step.data.value(QStringLiteral("exile")).toList()) {
                    if (!restored.contains(cardKey(step.playerId, QString::fromLatin1(ZoneNames::EXILE), id.toInt()))) {
                        kept.append(id);
                    }
                }
                step.data.insert(QStringLiteral("exile"), kept);
            }
            // CY3: a Dig's cards that a later discard (a connive's, after a replaced draw) moved on are put back in
            // hand before the Dig is undone.
            if (step.data.contains(QStringLiteral("hand"))) {
                QVariantList kept;
                for (const QVariant &id : step.data.value(QStringLiteral("hand")).toList()) {
                    if (!restored.contains(cardKey(step.playerId, QString::fromLatin1(ZoneNames::HAND), id.toInt()))) {
                        kept.append(id);
                    }
                }
                step.data.insert(QStringLiteral("hand"), kept);
            }
            return !restored.contains(
                cardKey(step.playerId, step.data.value(QStringLiteral("zone")).toString(), step.cardId));
        }
        case ResolveUndoStep::CardCounter:
            // KW-SUSPEND: a suspended card cast later in the same resolve comes back to exile before this is undone.
            return step.counterZone.isEmpty() ||
                   !restored.contains(cardKey(step.playerId, step.counterZone, step.cardId));
        case ResolveUndoStep::DayTime:
            return true; // no card is involved; it is undone in order like the others
        default:
            return true;
    }
}

/// #2790: a ChangeZoneAll's cards that went into a library may have been drawn or milled by a later step of the same
/// resolve (Time Reversal). Undoing that step puts them back in the library first, and it is checked on its own, so
/// step @p at is checked without them. #3061: the same for permanents that left the battlefield for a library.
void withoutTakenFromLibrary(ResolveUndoStep &step, const QList<ResolveUndoStep> &steps, int at)
{
    const bool left = step.kind == ResolveUndoStep::LeaveBattlefield;
    if (!left && (step.handler != QLatin1String("ZoneAll") || step.cardId >= 0 ||
                  step.data.value(QStringLiteral("zone")).toString() != QLatin1String(ZoneNames::DECK))) {
        return;
    }
    QSet<std::pair<int, int>> taken; // (player, card id)
    for (int later = at + 1; later < int(steps.size()); ++later) {
        const ResolveUndoStep &each = steps.at(later);
        if (each.kind == ResolveUndoStep::Draw) {
            for (int id : each.drawnCardIds) {
                taken.insert({each.playerId, id});
            }
        } else if (each.kind == ResolveUndoStep::Mill || each.kind == ResolveUndoStep::MillExile) {
            for (int id : each.milledCardIds) {
                taken.insert({each.playerId, id});
            }
        }
    }
    if (left) {
        step.leftBattlefield.removeIf([&](const ResolveSnapshotCard &snap) {
            return !snap.wasToken && snap.destinationZone == QLatin1String(ZoneNames::DECK) &&
                   taken.contains({snap.ownerId, snap.movedCardId});
        });
        return;
    }
    const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();     // owner, card id, old position
    const QVariantList fromIds = step.data.value(QStringLiteral("fromIds")).toList(); // old id of each triple, if kept
    const bool hasFromIds = fromIds.size() == cards.size() / 3;
    QVariantList kept;
    QVariantList keptFromIds;
    for (int i = 0; i + 2 < cards.size(); i += 3) {
        if (!taken.contains({cards.at(i).toInt(), cards.at(i + 1).toInt()})) {
            kept << cards.at(i) << cards.at(i + 1) << cards.at(i + 2);
            if (hasFromIds) {
                keptFromIds << fromIds.at(i / 3);
            }
        }
    }
    step.data.insert(QStringLiteral("cards"), kept);
    if (hasFromIds) {
        step.data.insert(QStringLiteral("fromIds"), keptFromIds);
    }
}

/// A Choose step whose permanent a later Choose step of the same resolve changed again (ClearNamedCard$ after a name
/// was chosen): undo runs the later step first, so this one is checked against the state the last later step left.
void settleChooseAfterLater(ResolveUndoStep &step, const QList<ResolveUndoStep> &steps, int at)
{
    if (step.handler != QLatin1String("Choose") || !step.data.contains(QStringLiteral("after"))) {
        return;
    }
    for (int later = int(steps.size()) - 1; later > at; --later) {
        const ResolveUndoStep &each = steps.at(later);
        if (each.kind == ResolveUndoStep::Handler && each.handler == step.handler && each.playerId == step.playerId &&
            each.cardId == step.cardId && each.data.contains(QStringLiteral("after"))) {
            step.data.insert(QStringLiteral("after"), each.data.value(QStringLiteral("after")));
            return;
        }
    }
}

/// A forced mana tap (ActivateAbility) whose mana a later DrainMana step of the same resolve took out of the pool: undo
/// puts that mana back first, so the tap is checked without the pool being in place yet.
void markTapDrainedLater(ResolveUndoStep &step, const QList<ResolveUndoStep> &steps, int at)
{
    if (step.handler != QLatin1String("Mana") || !step.data.contains(QStringLiteral("tap"))) {
        return;
    }
    QVariantList laterTaps;
    for (int later = at + 1; later < int(steps.size()); ++later) {
        const ResolveUndoStep &each = steps.at(later);
        if (each.handler == step.handler && each.playerId == step.playerId &&
            each.data.value(QStringLiteral("drain"), false).toBool()) {
            step.data.insert(QStringLiteral("drainedLater"), true);
            return;
        }
        if (each.handler == step.handler && each.playerId == step.playerId &&
            each.data.contains(QStringLiteral("tap"))) {
            laterTaps << each.data.value(QStringLiteral("tap"));
        }
    }
    // Later taps are undone first, so the pool has to hold this tap's mana and theirs together.
    step.data.insert(QStringLiteral("laterTaps"), laterTaps);
}

/// #2790: the cards a ChangeZoneAll took out of a hand or graveyard. Undoing it puts them back there first, so an
/// earlier draw or mill of the same resolve is checked without them.
void addSweptCards(const ResolveUndoStep &step, QSet<CardIdKey> &restored)
{
    const QString from = step.data.value(QStringLiteral("from")).toString();
    if (step.kind != ResolveUndoStep::Handler || step.handler != QLatin1String("ZoneAll") || step.cardId >= 0 ||
        (from != QLatin1String(ZoneNames::GRAVE) && from != QLatin1String(ZoneNames::HAND))) {
        return;
    }
    const bool gainControl = step.data.value(QStringLiteral("gainControl")).toBool();
    const QVariantList cards = step.data.value(QStringLiteral("cards")).toList(); // owner, card id, old position
    for (int i = 0; i + 2 < cards.size(); i += 3) {
        const int owner = cards.at(i).toInt();
        if (!gainControl || owner == step.playerId) { // another player's zone gave the card a new id
            restored.insert(cardKey(owner, from, cards.at(i + 1).toInt()));
        }
    }
}

/// The step with the ids of cards an undone move put back under a new id replaced by the new ones.
void remapRestoredIds(ResolveUndoStep &step, const QHash<CardIdKey, int> &remap)
{
    if (remap.isEmpty()) {
        return;
    }
    switch (step.kind) {
        case ResolveUndoStep::Draw:
            for (int &id : step.drawnCardIds) {
                id = remap.value(cardKey(step.playerId, QString::fromLatin1(ZoneNames::HAND), id), id);
            }
            break;
        case ResolveUndoStep::Mill:
        case ResolveUndoStep::MillExile:
            for (int &id : step.milledCardIds) {
                id = remap.value(cardKey(step.playerId, milledZone(step), id), id);
            }
            break;
        case ResolveUndoStep::LeaveBattlefield:
            for (ResolveSnapshotCard &snap : step.leftBattlefield) {
                if (!snap.wasToken) {
                    snap.movedCardId =
                        remap.value(cardKey(snap.ownerId, snapZone(snap), snap.movedCardId), snap.movedCardId);
                }
            }
            break;
        case ResolveUndoStep::CreateTokens:
            for (int &id : step.createdTokenIds) {
                id = remap.value(cardKey(step.playerId, QString::fromLatin1(ZoneNames::TABLE), id), id);
            }
            break;
        case ResolveUndoStep::Handler:
            if (step.data.contains(QStringLiteral("exile"))) {
                QVariantList ids = step.data.value(QStringLiteral("exile")).toList();
                for (QVariant &id : ids) {
                    id = remap.value(cardKey(step.playerId, QString::fromLatin1(ZoneNames::EXILE), id.toInt()),
                                     id.toInt());
                }
                step.data.insert(QStringLiteral("exile"), ids);
            }
            step.cardId = remap.value(
                cardKey(step.playerId, step.data.value(QStringLiteral("zone")).toString(), step.cardId), step.cardId);
            break;
        case ResolveUndoStep::CardCounter:
            if (!step.counterZone.isEmpty()) {
                step.cardId = remap.value(cardKey(step.playerId, step.counterZone, step.cardId), step.cardId);
            }
            break;
        default:
            break;
    }
}

} // namespace

QList<ResolveTableSlot> undoslots::capture(Server_Game *game)
{
    QList<ResolveTableSlot> tableSlots;
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        if (!table) {
            continue;
        }
        for (const Server_Card *c : table->getCards()) {
            tableSlots.append({p->getPlayerId(), c->getId(), c->getX(), c->getY()});
        }
    }
    return tableSlots;
}

void undoslots::restore(Server_Game *game, const QList<ResolveTableSlot> &tableSlots, GameEventStorage &ges)
{
    QList<ResolveTableSlot> pending;
    for (const ResolveTableSlot &slot : tableSlots) {
        Server_Player *p = findLivePlayer(game, slot.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *c = table ? table->getCard(slot.cardId) : nullptr;
        if (c && (c->getX() != slot.x || c->getY() != slot.y)) {
            pending.append(slot);
        }
    }
    // A card moves once its slot is free. A ring of cards that swapped places is broken by parking one of them on a
    // far slot first.
    int parked = 0;
    const int parkLimit = int(pending.size());
    for (bool moved = true; !pending.isEmpty();) {
        if (!moved) {
            if (parked++ >= parkLimit) {
                break;
            }
            const ResolveTableSlot stuck = pending.first();
            Server_Player *p = findLivePlayer(game, stuck.playerId);
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            Server_CardZone::ExactPlacementScope exact(table);
            table->moveCardInRow(ges, table->getCard(stuck.cardId), 3000 + 3 * parked, stuck.y);
        }
        moved = false;
        for (int i = 0; i < pending.size(); ++i) {
            const ResolveTableSlot slot = pending.at(i);
            Server_Player *p = findLivePlayer(game, slot.playerId);
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            bool taken = false;
            for (const Server_Card *other : table->getCards()) {
                taken = taken || (other->getId() != slot.cardId && other->getX() == slot.x && other->getY() == slot.y);
            }
            if (taken) {
                continue;
            }
            Server_Card *card = table->getCard(slot.cardId);
            {
                Server_CardZone::ExactPlacementScope exact(table);
                table->moveCardInRow(ges, card, slot.x, slot.y);
            }
            pending.removeAt(i);
            moved = true;
            break;
        }
    }
}

QString CardEffectResolver::checkUndo(Server_Game *game, const ResolveRecord &record)
{
    // Phase 1: check every precondition before mutating anything.
    if (!record.undoBlockedBy.isEmpty()) {
        return record.undoBlockedBy;
    }
    if (const CombatAdvance *advance = record.advance.get()) {
        // #2967: the server moved on by itself after this resolve; the snapshot says whether that can be taken back.
        if (const QString problem = combatadvance::check(game, *advance); !problem.isEmpty()) {
            return problem;
        }
    }
    Server_Player *caster = findLivePlayer(game, record.casterPlayerId);
    if (!caster) {
        return QStringLiteral("the caster is no longer in the game");
    }
    Server_Player *stackOwner =
        findLivePlayer(game, record.stackOwnerPlayerId >= 0 ? record.stackOwnerPlayerId : record.casterPlayerId);
    if (!stackOwner) {
        return QStringLiteral("the owner of the stack entry is no longer in the game");
    }
    Server_CardZone *casterStack = stackOwner->getZones().value(ZoneNames::STACK);
    // Where the spell went: the graveyard, or the zone a replacement sent it to.
    Server_Player *spellOwner =
        record.spellOwnerPlayerId < 0 ? caster : findLivePlayer(game, record.spellOwnerPlayerId);
    if (!spellOwner) {
        return QStringLiteral("the owner of the spell is no longer in the game");
    }
    Server_CardZone *casterGrave = spellOwner->getZones().value(
        record.spellZone.isEmpty() ? QString::fromLatin1(ZoneNames::GRAVE) : record.spellZone);
    const int spellNowId = record.spellMovedCardId >= 0 ? record.spellMovedCardId : record.spellCardId;
    if (!casterStack || !casterGrave) {
        return QStringLiteral("caster zones are unavailable");
    }
    // A resolved Omen is in a library, which addresses its cards by position.
    const int spellNowAt = milledCardRef(casterGrave, spellNowId);
    if (!record.noSpell && !record.spellPlaced && !record.spellWasToken && spellNowAt < 0) {
        return QStringLiteral("%1 is no longer in the %2")
            .arg(record.spellNameHidden || record.spellName.isEmpty() ? QStringLiteral("the resolved spell")
                                                                      : record.spellName,
                 record.spellZone.isEmpty() || record.spellZone == QLatin1String(ZoneNames::GRAVE)
                     ? QStringLiteral("graveyard")
                 : record.spellZone == QLatin1String(ZoneNames::DECK) ? QStringLiteral("library")
                                                                      : record.spellZone);
    }

    QSet<CardIdKey> restoredByLater; // cards a later step of this resolve puts back (in reverse order) before this one
    QList<QSet<CardIdKey>> restoredAfter(record.steps.size());
    for (int i = int(record.steps.size()) - 1; i >= 0; --i) {
        restoredAfter[i] = restoredByLater;
        if (movesRememberedCard(record.steps.at(i))) {
            restoredByLater.insert(restoredKeyOf(record.steps.at(i)));
        }
        const ResolveUndoStep &later = record.steps.at(i);
        if (later.kind == ResolveUndoStep::LeaveBattlefield) {
            // A card a later step moves off the battlefield is put back on the battlefield by that step's undo before
            // this one is checked, so its move off the battlefield is not a reason for an earlier step to fail.
            for (const ResolveSnapshotCard &snap : later.leftBattlefield) {
                if (!snap.wasToken) {
                    restoredByLater.insert(cardKey(snap.playerId, QString::fromLatin1(ZoneNames::TABLE), snap.cardId));
                }
            }
        }
        addSweptCards(later, restoredByLater);
        if (later.kind == ResolveUndoStep::Discard) { // F1-4: a discard of cards an earlier step put in hand
            for (const QVariant &id : later.data.value(QStringLiteral("fromIds")).toList()) {
                restoredByLater.insert(cardKey(later.playerId, QString::fromLatin1(ZoneNames::HAND), id.toInt()));
            }
        }
    }
    for (int stepIndex = 0; stepIndex < record.steps.size(); ++stepIndex) {
        ResolveUndoStep step = record.steps.at(stepIndex);
        if (!withoutRestored(step, restoredAfter.at(stepIndex))) {
            continue; // every card of it is put back by a later step's undo; that step is checked on its own
        }
        switch (step.kind) {
            case ResolveUndoStep::Draw: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                if (!p) {
                    return QStringLiteral("an affected player is no longer in the game");
                }
                Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
                Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
                if (!hand || !deck) {
                    return QStringLiteral("%1's zones are unavailable").arg(p->getPlayerName());
                }
                // A card this resolve drew and then discarded is in the graveyard; the later Discard step's
                // undo puts it back in hand before this step runs (PROMPT-AFTER).
                QSet<int> discardedLater;
                for (int later = stepIndex + 1; later < int(record.steps.size()); ++later) {
                    const ResolveUndoStep &laterStep = record.steps.at(later);
                    if (laterStep.kind == ResolveUndoStep::Discard && laterStep.playerId == step.playerId) {
                        for (int id : laterStep.discardedCardIds) {
                            discardedLater.insert(id);
                        }
                    }
                }
                for (int cardId : step.drawnCardIds) {
                    if (!hand->getCard(cardId) && !discardedLater.contains(cardId)) {
                        return QStringLiteral("a card drawn by %1 is no longer in hand").arg(p->getPlayerName());
                    }
                }
                break;
            }
            case ResolveUndoStep::Discard: {
                const QString problem = resolvearms::checkDiscardUndo(game, step);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
            case ResolveUndoStep::EotBuff:
                break; // buffs that already expired or whose card left are simply not there to remove
            case ResolveUndoStep::Counter: {
                const QString problem = checkCounterStep(game, step);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
            case ResolveUndoStep::Life: {
                const QString problem = resolvearms::checkLifeUndo(game, step);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
            case ResolveUndoStep::Mill:
            case ResolveUndoStep::MillExile: {
                const QString problem = resolvearms::checkMillUndo(game, step);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
            case ResolveUndoStep::Damage:
                break; // damage that is gone (turn change, card moved by hand) is skipped, not a refusal
            case ResolveUndoStep::DayTime:
                // Undone in reverse: a later change of the same resolve has left the state this one set, so this one
                // is checked against what that later step will put back, the last one against the live state.
                {
                    int expectedNow = int(game->getDayTime());
                    for (int later = stepIndex + 1; later < int(record.steps.size()); ++later) {
                        if (record.steps.at(later).kind == ResolveUndoStep::DayTime) {
                            expectedNow = record.steps.at(later).dayTimeBefore;
                            break;
                        }
                    }
                    if (expectedNow != step.dayTimeAfter) {
                        return QStringLiteral("the time of day has changed since the resolve");
                    }
                }
                break;
            case ResolveUndoStep::CardCounter: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                if (!step.counterZone.isEmpty()) {
                    // KW-SUSPEND: counters taken off a card in exile.
                    Server_CardZone *holder = p ? p->getZones().value(step.counterZone) : nullptr;
                    if (!holder || !holder->getCard(step.cardId)) {
                        return QStringLiteral("a card whose counters changed has left %1").arg(step.counterZone);
                    }
                    break;
                }
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                bool leftLater = false; // a later step of this resolve moved it away; its undo puts it back first
                for (int later = stepIndex + 1; later < int(record.steps.size()) && !leftLater; ++later) {
                    const ResolveUndoStep &laterStep = record.steps.at(later);
                    if (laterStep.kind == ResolveUndoStep::LeaveBattlefield) {
                        for (const ResolveSnapshotCard &snap : laterStep.leftBattlefield) {
                            if (snap.playerId == step.playerId && snap.cardId == step.cardId) {
                                leftLater = true;
                            }
                        }
                    }
                }
                if (!leftLater && (!table || !table->getCard(step.cardId))) {
                    return QStringLiteral("a permanent whose counters changed is no longer on the battlefield");
                }
                break;
            }
            case ResolveUndoStep::CreateTokens: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (!table) {
                    return QStringLiteral("an affected player is no longer in the game");
                }
                // A token this resolve itself killed (lethal damage in a fight) is put back by the later
                // LeaveBattlefield step's undo before this one runs, under a new id (see remapRestoredIds).
                QSet<int> restoredLater;
                for (int later = stepIndex + 1; later < int(record.steps.size()); ++later) {
                    const ResolveUndoStep &laterStep = record.steps.at(later);
                    if (laterStep.kind != ResolveUndoStep::LeaveBattlefield) {
                        continue;
                    }
                    for (const ResolveSnapshotCard &snap : laterStep.leftBattlefield) {
                        if (snap.wasToken && snap.playerId == step.playerId) {
                            restoredLater.insert(snap.cardId);
                        }
                    }
                }
                for (int cardId : step.createdTokenIds) {
                    if (restoredLater.contains(cardId)) {
                        continue;
                    }
                    if (!table->getCard(cardId)) {
                        return QStringLiteral("a token created by %1 has moved or is gone")
                            .arg(record.spellNameHidden || record.spellName.isEmpty()
                                     ? QStringLiteral("the resolved spell")
                                     : record.spellName);
                    }
                }
                break;
            }
            case ResolveUndoStep::Handler: {
                const EffectHandler *handler = EffectHandlerRegistry::instance().findFamily(step.handler);
                if (!handler) {
                    return QStringLiteral("this resolve used an effect (%1) the server no longer has")
                        .arg(step.handler);
                }
                withoutTakenFromLibrary(step, record.steps, stepIndex);
                markTapDrainedLater(step, record.steps, stepIndex);
                settleChooseAfterLater(step, record.steps, stepIndex);
                if (step.handler == QLatin1String("GainControl") &&
                    restoredAfter.at(stepIndex).contains(
                        cardKey(step.playerId, QString::fromLatin1(ZoneNames::TABLE), step.cardId))) {
                    step.data.insert(QStringLiteral("putBackFirst"), true);
                }
                if (const QString reason = handler->checkUndo(game, step); !reason.isEmpty()) {
                    return reason;
                }
                break;
            }
            case ResolveUndoStep::Designation: {
                if (step.designation == Command_SetDesignation::CITYS_BLESSING) {
                    if (!findLivePlayer(game, step.playerId) || !game->hasCitysBlessing(step.playerId)) {
                        return QStringLiteral("the city's blessing changed since the resolve");
                    }
                    break;
                }
                int holderNow = game->getDesignationHolder(step.designation);
                for (int later = stepIndex + 1; later < int(record.steps.size()); ++later) {
                    const ResolveUndoStep &next = record.steps.at(later);
                    if (next.kind == ResolveUndoStep::Designation && next.designation == step.designation) {
                        holderNow = next.previousHolder; // what the later step puts back before this one is undone
                        break;
                    }
                }
                if (holderNow != step.playerId) {
                    return QStringLiteral("the monarch or initiative has changed hands since the resolve");
                }
                if (step.previousHolder != -1 && !findLivePlayer(game, step.previousHolder)) {
                    return QStringLiteral("the previous holder is no longer in the game");
                }
                break;
            }
            case ResolveUndoStep::CounterSpell: {
                const QString problem = resolvearms::checkCounterSpellUndo(game, record.steps, stepIndex);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
            case ResolveUndoStep::LeaveBattlefield: {
                QList<ResolveUndoStep> steps = record.steps;
                steps[stepIndex] = step; // without the cards a later step puts back
                withoutTakenFromLibrary(steps[stepIndex], record.steps, stepIndex);
                const ResolveUndoStep checked = creaturedamage::withoutShuffledAway(steps, stepIndex);
                const QString problem = creaturedamage::checkLeaveStep(game, checked);
                if (!problem.isEmpty()) {
                    return problem;
                }
                break;
            }
        }
    }
    return {};
}

QString CardEffectResolver::undo(Server_Game *game, const ResolveRecord &record, GameEventStorage &ges)
{
    const Server_Game::ResolveUndoScope undoing(game);
    if (const QString problem = checkUndo(game, record); !problem.isEmpty()) {
        return problem;
    }
    Server_Player *stackOwner =
        findLivePlayer(game, record.stackOwnerPlayerId >= 0 ? record.stackOwnerPlayerId : record.casterPlayerId);
    Server_CardZone *casterStack = stackOwner ? stackOwner->getZones().value(ZoneNames::STACK) : nullptr;
    Server_Player *spellOwner = record.spellOwnerPlayerId < 0 ? findLivePlayer(game, record.casterPlayerId)
                                                              : findLivePlayer(game, record.spellOwnerPlayerId);
    Server_CardZone *casterGrave =
        spellOwner ? spellOwner->getZones().value(record.spellZone.isEmpty() ? QString::fromLatin1(ZoneNames::GRAVE)
                                                                             : record.spellZone)
                   : nullptr;
    const int spellNowId = record.spellMovedCardId >= 0 ? record.spellMovedCardId : record.spellCardId;
    const int spellNowAt = casterGrave ? milledCardRef(casterGrave, spellNowId) : -1;

    // Phase 2: apply exact inverse operations in reverse order. The offers this resolve made go first.
    if (record.advance) {
        combatadvance::apply(game, *record.advance, ges);
    }
    effectsupport::withdrawOffers(game, record.offeredTokens, ges);
    for (const ResolvedLimitUse &use : record.resolvedLimitUses) {
        Server_Player *holder = findLivePlayer(game, use.playerId);
        Server_CardZone *zone = holder ? holder->getZones().value(use.zone) : nullptr;
        Server_Card *watcher = zone ? zone->getCard(use.cardId) : nullptr;
        if (watcher && watcher->getActivationCount(use.key, use.epoch) > 0) {
            watcher->addActivation(use.key, use.epoch, -1);
        }
    }
    Server_Card *spellBack = nullptr;   // the spell once it is back on the stack
    QMap<QPair<int, int>, int> leftIds; // (controller, id) of a permanent that left -> the id it has again
    if (record.noSpell) {
        // A state-based action has no spell. F1-6: one that only ran in part never left the stack, but may have lost
        // the arrows at what its first part moved.
        spellBack = record.spellCardId >= 0 ? casterStack->getCard(record.spellCardId) : nullptr;
    } else if (record.spellPlaced) {
        // The handler that placed the spell brings it back to the stack when its own step is undone.
    } else if (record.spellGroupAdvanced && casterStack->getCard(record.spellCardId) &&
               casterStack->getCard(record.spellCardId)->isOfferedTrigger()) {
        // G1a: the group's token stayed on the stack; the member this resolve took goes back in front of the others.
        Server_Card *group = casterStack->getCard(record.spellCardId);
        group->restoreOfferedMember(record.groupMember);
        effectsupport::refreshOfferGroupText(stackOwner, group, ges);
        spellBack = group;
    } else if (record.spellGroupAdvanced || record.spellWasToken) {
        Server_Card *restoredSpell = recreateToken(stackOwner, ZoneNames::STACK, record.spellSnapshot, ges);
        restoreCardState(stackOwner, ZoneNames::STACK, restoredSpell, record.spellSnapshot, ges);
        spellBack = restoredSpell;
        if (restoredSpell != nullptr) {
            game->stack().setStackSlot(stackOwner->getPlayerId(), restoredSpell->getId(), record.globalStackIndex);
        }
    } else {
        CardToMove spellReturn;
        spellReturn.set_card_id(spellNowAt);
        spellReturn.set_face_down(record.spellSnapshot.faceDown);
        const int stackPos = qMin(record.originalStackIndex, casterStack->getCards().size());
        Server_Card *returning = casterGrave->getCard(spellNowAt);
        {
            const Server_AbstractPlayer::CrossOwnerMoves cross(stackOwner);
            const Server_AbstractPlayer::RestoringSpell restoring(stackOwner); // G6: an undo is not a second cast
            mutators::moveCard(stackOwner, ges, casterGrave, {&spellReturn}, casterStack, stackPos, 0, false);
        }
        // Coming back from another player's zone gives the card a new id.
        const int backId = returning ? returning->getId() : record.spellCardId;
        restoreCardState(stackOwner, ZoneNames::STACK, casterStack->getCard(backId), record.spellSnapshot, ges);
        spellBack = casterStack->getCard(backId);
        game->stack().setStackSlot(stackOwner->getPlayerId(), backId, record.globalStackIndex);
    }

    QHash<CardIdKey, int> restoredIds; // old id -> id the card has after the later move that took it was undone
    /// A countered spell's arrow to draw again once every step is undone (its target may move later in the undo).
    struct RestoredArrow
    {
        Server_Card *spell;
        int drawerId;
        ResolveArrowSnapshot snap;
    };
    QList<RestoredArrow> restoredArrows;
    for (int i = record.steps.size() - 1; i >= 0; --i) {
        ResolveUndoStep step = record.steps.at(i);
        remapRestoredIds(step, restoredIds);
        switch (step.kind) {
            case ResolveUndoStep::LeaveBattlefield: {
                const QMap<QPair<int, int>, int> ids = creaturedamage::undoLeaveStep(game, step, ges);
                for (auto it = ids.cbegin(); it != ids.cend(); ++it) {
                    leftIds.insert(it.key(), it.value());
                    restoredIds.insert(cardKey(it.key().first, QString::fromLatin1(ZoneNames::TABLE), it.key().second),
                                       it.value());
                }
                break;
            }
            case ResolveUndoStep::CounterSpell: {
                const ResolveSnapshotCard &snap = step.countered;
                Server_Player *holder = findLivePlayer(game, snap.playerId);
                if (Server_Card *restored = resolvearms::undoCounterSpellStep(game, step, ges)) {
                    if (restored->getId() != snap.cardId) {
                        leftIds.insert({snap.playerId, snap.cardId}, restored->getId()); // arrows follow it
                    }
                    for (const ResolveArrowSnapshot &arrowSnap : step.counteredArrows) {
                        restoredArrows.append(
                            {restored, arrowSnap.startPlayerId >= 0 ? arrowSnap.startPlayerId : holder->getPlayerId(),
                             arrowSnap});
                    }
                }
                break;
            }
            case ResolveUndoStep::CreateTokens: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                if (step.data.contains(QStringLiteral("imprintSourceId"))) {
                    // IMPRINT-TOKENS: take the tokens off the source's imprinted set again.
                    Server_Player *holder =
                        findLivePlayer(game, step.data.value(QStringLiteral("imprintSourcePlayerId")).toInt());
                    Server_CardZone *holderTable = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
                    Server_Card *source =
                        holderTable ? holderTable->getCard(step.data.value(QStringLiteral("imprintSourceId")).toInt())
                                    : nullptr;
                    if (source) {
                        QList<int> imprintedIds;
                        for (const QVariant &id : step.data.value(QStringLiteral("imprintTokenIds")).toList()) {
                            imprintedIds.append(id.toInt());
                        }
                        QList<Server_Card *> keep;
                        for (Server_Card *card : source->getImprintedCards()) {
                            if (!imprintedIds.contains(card->getId())) {
                                keep.append(card);
                            }
                        }
                        // The set this resolve replaced comes back (the ones still on the battlefield).
                        const QVariantList earlierPlayers =
                            step.data.value(QStringLiteral("imprintEarlierPlayerIds")).toList();
                        const QVariantList earlierCards =
                            step.data.value(QStringLiteral("imprintEarlierCardIds")).toList();
                        QList<Server_Card *> restored;
                        for (int k = 0; k < earlierCards.size() && k < earlierPlayers.size(); ++k) {
                            Server_Player *owner = findLivePlayer(game, earlierPlayers.at(k).toInt());
                            Server_CardZone *ownerTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
                            if (Server_Card *card =
                                    ownerTable ? ownerTable->getCard(earlierCards.at(k).toInt()) : nullptr) {
                                restored.append(card);
                            }
                        }
                        for (Server_Card *card : keep) {
                            if (!restored.contains(card)) {
                                restored.append(card);
                            }
                        }
                        source->setImprintedCards(restored);
                    }
                }
                QList<Server_Card *> tokensToRemove;
                tokensToRemove.reserve(step.createdTokenIds.size());
                QList<int> removedTokenIds;
                removedTokenIds.reserve(step.createdTokenIds.size());
                for (int k = step.createdTokenIds.size() - 1; k >= 0; --k) {
                    game->removeEndStepDuty(step.playerId, step.createdTokenIds.at(k)); // TOKEN-ATEOT
                    if (Server_Card *token = table->getCard(step.createdTokenIds.at(k))) {
                        tokensToRemove.append(token);
                        removedTokenIds.prepend(token->getId());
                    }
                }
                if (!tokensToRemove.isEmpty()) {
                    // Destroy all created tokens in one batched move so LKI snapshot work shares one BoardEvalScope.
                    moveCards(ges, p, table, tokensToRemove, p->getZones().value(ZoneNames::GRAVE), 0);
                    // The redo makes the same tokens as this run: hand their ids back in creation order.
                    p->releaseTokenIdsInCreationOrder(removedTokenIds);
                }
                if (step.combatBefore) {
                    effectsupport::withdrawOffers(game, step.blockOffers, ges);
                    // TOKEN-BLOCKING: the blocks the tokens made. Removing a token keeps its attacker flagged as
                    // blocked, so the snapshot goes back; steps are undone last-first, so the earliest one wins.
                    game->getCombat() = *step.combatBefore;
                    combat::sendChanged(game, ges);
                }
                break;
            }
            case ResolveUndoStep::Discard: {
                const QVariantList fromIds = step.data.value(QStringLiteral("fromIds")).toList();
                Server_Player *dp = findLivePlayer(game, step.playerId);
                Server_CardZone *hand = dp ? dp->getZones().value(ZoneNames::HAND) : nullptr;
                QSet<int> handBefore;
                for (const Server_Card *c : hand ? hand->getCards() : QList<Server_Card *>()) {
                    handBefore.insert(c->getId());
                }
                resolvearms::undoDiscardStep(game, step, ges);
                // F1-4: the cards are back in hand under new ids; an earlier step that put them there is undone next.
                // Cards come back last-discarded first, so they are matched by the order they were discarded in.
                if (hand && fromIds.size() == step.discardedCardIds.size()) {
                    QList<int> fresh;
                    for (const Server_Card *c : hand->getCards()) {
                        if (!handBefore.contains(c->getId())) {
                            fresh.append(c->getId());
                        }
                    }
                    if (fresh.size() == fromIds.size()) {
                        for (int k = 0; k < fresh.size(); ++k) {
                            restoredIds.insert(cardKey(step.playerId, QString::fromLatin1(ZoneNames::HAND),
                                                       fromIds.at(fromIds.size() - 1 - k).toInt()),
                                               fresh.at(k));
                        }
                    }
                }
                break;
            }
            case ResolveUndoStep::EotBuff:
                resolvearms::undoPumpStep(game, step, ges);
                break;
            case ResolveUndoStep::Life:
                resolvearms::undoLifeStep(game, step, ges);
                break;
            case ResolveUndoStep::Mill:
            case ResolveUndoStep::MillExile:
                resolvearms::undoMillStep(game, step, ges);
                break;
            case ResolveUndoStep::Handler: {
                const bool chained = movesRememberedCard(step);
                Server_Player *mover = chained ? findLivePlayer(game, originPlayerOf(step)) : nullptr;
                Server_CardZone *originZone =
                    mover ? mover->getZones().value(step.data.value(QStringLiteral("origin")).toString()) : nullptr;
                QSet<int> beforeIds;
                for (const Server_Card *c : originZone ? originZone->getCards() : QList<Server_Card *>()) {
                    beforeIds.insert(c->getId());
                }
                Server_Card *controlMovedCard = nullptr;
                if (step.handler == QLatin1String("GainControl") && step.data.value(QStringLiteral("moved")).toBool()) {
                    Server_Player *taker = findLivePlayer(game, step.playerId);
                    Server_CardZone *takerTable = taker ? taker->getZones().value(ZoneNames::TABLE) : nullptr;
                    controlMovedCard = takerTable ? takerTable->getCard(step.cardId) : nullptr;
                }
                const qsizetype buffsBefore = game->buffs().getEotBuffs().size();
                EffectHandlerRegistry::instance().findFamily(step.handler)->undo(game, step, ges);
                // A family that only adds buffs leaves them to the record's state delta. A record without one (a mana
                // ability's rider) takes them back here.
                if (!record.delta && game->buffs().getEotBuffs().size() == buffsBefore) {
                    game->buffs().removeEotBuffs(step.addedBuffs);
                }
                for (const Server_Card *c : originZone ? originZone->getCards() : QList<Server_Card *>()) {
                    if (!beforeIds.contains(c->getId())) {
                        restoredIds.insert(restoredKeyOf(step), c->getId());
                        break;
                    }
                }
                if (controlMovedCard && step.data.contains(QStringLiteral("fromCardId"))) {
                    const int fromId = step.data.value(QStringLiteral("from")).toInt();
                    const int fromCardId = step.data.value(QStringLiteral("fromCardId")).toInt();
                    if (controlMovedCard->getZone() && controlMovedCard->getZone()->getPlayer() &&
                        controlMovedCard->getZone()->getPlayer()->getPlayerId() == fromId) {
                        leftIds.insert({fromId, fromCardId}, controlMovedCard->getId());
                        restoredIds.insert(cardKey(fromId, QString::fromLatin1(ZoneNames::TABLE), fromCardId),
                                           controlMovedCard->getId());
                    }
                }
                break;
            }
            case ResolveUndoStep::Counter:
                undoCounterStep(game, step, ges);
                break;
            case ResolveUndoStep::Designation:
                game->revertDesignation(step, ges);
                break;
            case ResolveUndoStep::DayTime:
                game->setDayTime(Server_Game::DayTime(step.dayTimeBefore));
                game->showDayNightBoundFaces(ges, false); // the faces come back with the state, no Transformed events
                break;
            case ResolveUndoStep::Damage:
                creaturedamage::undoDamageStep(game, step, ges);
                break;
            case ResolveUndoStep::CardCounter: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                if (!step.counterZone.isEmpty()) {
                    // KW-SUSPEND: a card in exile has no client command for counters; set it directly.
                    Server_CardZone *holder = p ? p->getZones().value(step.counterZone) : nullptr;
                    if (Server_Card *held = holder ? holder->getCard(step.cardId) : nullptr) {
                        const int curId = (step.counterType.isEmpty() || step.counterIdExact)
                                              ? step.counterId
                                              : held->counterIdForType(step.counterType);
                        if (curId >= 0) {
                            (void)mutators::setCardCounter(ges, p->getPlayerId(), holder, held, curId, step.counterType,
                                                           qMax(0, held->getCounter(curId) - step.delta));
                        }
                    }
                    break;
                }
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                // F2-7: a permanent that died in this resolve was put back above, under a new id.
                const int cardId = leftIds.value({step.playerId, step.cardId}, step.cardId);
                const Server_Card *c = table ? table->getCard(cardId) : nullptr;
                if (c && step.counterIdExact) {
                    // A removal recorded the id it took the counter from: it comes back under that id and name.
                    auto *card = table->getCard(cardId);
                    (void)mutators::setCardCounter(ges, p->getPlayerId(), table, card, step.counterId, step.counterType,
                                                   qMax(0, card->getCounter(step.counterId) - step.delta));
                } else if (c) {
                    Command_SetCardCounter cmd;
                    cmd.set_zone(ZoneNames::TABLE);
                    cmd.set_card_id(cardId);
                    if (step.counterType.isEmpty()) {
                        cmd.set_counter_id(step.counterId);
                    } else {
                        cmd.set_counter_type(step.counterType.toStdString());
                    }
                    const int curId =
                        step.counterType.isEmpty() ? step.counterId : c->counterIdForType(step.counterType);
                    const int cur = curId >= 0 ? c->getCounter(curId) : 0;
                    cmd.set_counter_value(qMax(0, cur - step.delta));
                    ResponseContainer rc(0);
                    p->cmdSetCardCounter(cmd, rc, ges);
                }
                if (step.data.contains(QStringLiteral("removeDuty"))) {
                    // RemovePhase$: the duty this step armed goes with it; an earlier duty of the same card and source
                    // (another resolve) stays.
                    const QString dutySource = step.data.value(QStringLiteral("removeDuty")).toString();
                    QList<EndStepDuty> kept = game->getEndStepDuties();
                    for (int at = int(kept.size()) - 1; at >= 0; --at) {
                        if (kept[at].playerId == step.playerId && kept[at].cardId == step.cardId &&
                            kept[at].source == dutySource && kept[at].conditionSourceZoneChanges == step.delta) {
                            kept.removeAt(at);
                            break;
                        }
                    }
                    game->removeEndStepDuty(step.playerId, step.cardId, dutySource);
                    for (const EndStepDuty &keep : kept) {
                        if (keep.playerId == step.playerId && keep.cardId == step.cardId && keep.source == dutySource) {
                            game->reinstateEndStepDuty(keep);
                        }
                    }
                }
                break;
            }
            case ResolveUndoStep::EnterHaste: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (Server_Card *hasty = table ? table->getCard(step.cardId) : nullptr) {
                    hasty->setEnterHaste(false);
                }
                break;
            }
            case ResolveUndoStep::TributePaid: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (Server_Card *paid = table ? table->getCard(step.cardId) : nullptr) {
                    paid->setTributePaid(false);
                    paid->setTributeDeclined(false);
                }
                break;
            }
            case ResolveUndoStep::Renowned: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (Server_Card *renowned = table ? table->getCard(step.cardId) : nullptr) {
                    renowned->setRenowned(false);
                }
                break;
            }
            case ResolveUndoStep::Draw: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
                Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
                // Put cards back on top of library in reverse draw order so the library's top
                // order matches what it was before the resolve.
                for (int k = step.drawnCardIds.size() - 1; k >= 0; --k) {
                    const int cardId = step.drawnCardIds.at(k);
                    CardToMove ret;
                    ret.set_card_id(cardId);
                    mutators::moveCard(p, ges, hand, {&ret}, deck, 0, 0, false, false);
                    p->forgetDrawnCard(cardId);
                }
                break;
            }
        }
    }

    QList<ResolveTableSlot> tableSlots = record.tableSlots;
    if (!leftIds.isEmpty()) {
        for (ResolveTableSlot &slot : tableSlots) {
            slot.cardId = leftIds.value({slot.playerId, slot.cardId}, slot.cardId);
        }
    }
    undoslots::restore(game, tableSlots, ges);

    // KW-SUSPEND: an offer whose source sat outside the battlefield and was moved by this resolve (the suspend cast
    // takes the card from exile) came back before its source did; point it at the card it is again. The same holds
    // for a source that left the battlefield as the ability resolved (Sensei's Divining Top puts itself on the
    // library): an empty zone name means the battlefield.
    if (spellBack && spellBack->isOfferedTrigger() && !spellBack->getOfferedTriggerSource()) {
        const ResolveSnapshotCard &snap = record.spellSnapshot;
        const QString sourceZoneName = snap.offeredTriggerSourceZone.isEmpty() ? QString::fromLatin1(ZoneNames::TABLE)
                                                                               : snap.offeredTriggerSourceZone;
        if (Server_Player *holder = findLivePlayer(game, snap.offeredTriggerSourcePlayerId)) {
            if (Server_CardZone *sourceZone = holder->getZones().value(sourceZoneName)) {
                const int sourceId = restoredIds.value(
                    cardKey(snap.offeredTriggerSourcePlayerId, sourceZoneName, snap.offeredTriggerSourceId),
                    snap.offeredTriggerSourceId);
                if (Server_Card *source = sourceZone->getCard(sourceId)) {
                    spellBack->setOfferedCantCopy(snap.offeredCantCopy);
                    if (snap.offeredAbility >= 0) {
                        spellBack->setOfferedAbility(snap.offeredAbility, source, true);
                    } else {
                        spellBack->setOfferedTrigger(snap.offeredTrigger, source, true);
                    }
                }
            }
        }
    }

    // The spell is back on the stack with the targets it had: draw its arrows again (this only restores them, so
    // nothing is noted as a new target).
    auto redrawArrow = [&](Server_Card *spell, Server_Player *drawer, const ResolveArrowSnapshot &arrowSnap) {
        if (!spell || !drawer || !spell->getZone() || spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
            return;
        }
        Server_Player *targetPlayer = findLivePlayer(game, arrowSnap.targetPlayerId);
        if (!targetPlayer) {
            return;
        }
        Server_ArrowTarget *targetItem = targetPlayer;
        int targetCardId = arrowSnap.targetCardId;
        if (!arrowSnap.targetZone.isEmpty()) {
            if (arrowSnap.targetZone == QLatin1String(ZoneNames::TABLE)) {
                targetCardId = leftIds.value({arrowSnap.targetPlayerId, targetCardId}, targetCardId);
            }
            Server_CardZone *targetZone = targetPlayer->getZones().value(arrowSnap.targetZone);
            targetItem = targetZone ? targetZone->getCard(targetCardId) : nullptr;
        }
        if (!targetItem) {
            return; // the target is gone
        }
        const QList<Server_Arrow *> drawn = arrowsFrom(drawer, spell);
        if (std::any_of(drawn.cbegin(), drawn.cend(),
                        [targetItem](const Server_Arrow *arrow) { return arrow->getTargetItem() == targetItem; })) {
            return; // F1-6: a spell that stayed on the stack still has this one
        }
        int arrowId = arrowSnap.id;
        if (arrowId < 0 || drawer->getArrows().contains(arrowId)) {
            arrowId = game->generateArrowId();
        }
        auto *arrow = new Server_Arrow(arrowId, spell, targetItem, arrowSnap.arrowColor, arrowSnap.phaseCreated,
                                       arrowSnap.phaseDeleted);
        arrow->setDrawnLegality(static_cast<Server_Arrow::DrawnLegality>(arrowSnap.drawnLegality));
        arrow->setDrawnLegalLinks(arrowSnap.drawnLegalLinks);
        drawer->addArrow(arrow);
        Event_CreateArrow event;
        ServerInfo_Arrow *arrowInfo = event.mutable_arrow_info();
        arrow->getInfo(arrowInfo);
        ges.enqueueGameEvent(event, drawer->getPlayerId());
    };
    // A spell the PermanentEnters step put on the battlefield came back to the stack through a plain move, which
    // forgets what it was cast with (X, kicker, modes, mana spent). Put the rules state from the resolve's start back.
    if (record.spellPlaced && !record.noSpell && !spellBack) {
        Server_Card *takenBack = casterStack->getCard(record.spellCardId);
        restoreCardState(stackOwner, ZoneNames::STACK, takenBack, record.spellSnapshot, ges);
        if (takenBack) {
            game->buffs().restampStackBuffs(takenBack);
        }
        spellBack = takenBack; // its targets and arrows come back below, like any other spell's
    }
    if (record.spellBestowed) {
        // The move back to the stack forgot the bestow cost.
        if (Server_Card *back = spellBack ? spellBack : casterStack->getCard(record.spellCardId)) {
            back->setCastMode(CastMode::Bestow);
        }
    }
    if (spellBack && spellBack->getZone() == casterStack) {
        spellBack->setVanishedTargets(record.spellVanishedTargets);
        spellBack->setVanishedFacts(record.spellVanishedFacts);
        for (const ResolveArrowSnapshot &arrowSnap : record.spellArrows) {
            // Back to whoever drew it: another player's pointer must not come back as one of the caster's targets.
            Server_Player *drawer =
                arrowSnap.startPlayerId >= 0 ? findLivePlayer(game, arrowSnap.startPlayerId) : stackOwner;
            redrawArrow(spellBack, drawer, arrowSnap);
        }
    }
    for (const RestoredArrow &each : restoredArrows) {
        redrawArrow(each.spell, findLivePlayer(game, each.drawerId), each.snap);
    }
    game->restoreEndedEffects(record, spellBack, ges);
    if (record.advance) {
        combatadvance::putDiedBack(game, *record.advance, leftIds, ges);
    }

    return {};
}
