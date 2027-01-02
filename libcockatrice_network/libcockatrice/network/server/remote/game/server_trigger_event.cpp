#include "server_trigger_event.h"

#include "server_card.h"

Server_Card *TriggerEventRecord::cardPtr() const
{
    auto *seen = static_cast<Server_Card *>(card.data());
    return seen && cardZoneChanges >= 0 && seen->getZoneChanges() != cardZoneChanges ? nullptr : seen;
}

Server_Card *TriggerEventRecord::newCardPtr() const
{
    auto *seen = static_cast<Server_Card *>(newCard.data());
    return seen && newCardZoneChanges >= 0 && seen->getZoneChanges() == newCardZoneChanges ? seen : nullptr;
}

Server_Card *TriggerEventRecord::attackerPtr() const
{
    auto *seen = static_cast<Server_Card *>(attacker.data());
    return seen && attackerZoneChanges >= 0 && seen->getZoneChanges() == attackerZoneChanges ? seen : nullptr;
}

Server_Card *TriggerEventRecord::blockerPtr() const
{
    auto *seen = static_cast<Server_Card *>(blocker.data());
    return seen && blockerZoneChanges >= 0 && seen->getZoneChanges() == blockerZoneChanges ? seen : nullptr;
}

Server_Card *TriggerEventRecord::damageSourcePtr() const
{
    auto *seen = static_cast<Server_Card *>(damageSource.data());
    return seen && damageSourceZoneChanges >= 0 && seen->getZoneChanges() == damageSourceZoneChanges ? seen : nullptr;
}

Server_Card *TriggerEventRecord::damagedCardPtr() const
{
    auto *seen = static_cast<Server_Card *>(damagedCard.data());
    return seen && damagedCardZoneChanges >= 0 && seen->getZoneChanges() == damagedCardZoneChanges ? seen : nullptr;
}

Server_Card *TriggerEventRecord::spellPtr() const
{
    return static_cast<Server_Card *>(spell.data());
}

Server_Card *TriggerEventRecord::sourceSaPtr() const
{
    return static_cast<Server_Card *>(sourceSa.data());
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

QList<Server_Card *> TriggerEventRecord::eventAttackerPtrs() const
{
    return sameObjects(eventAttackers, eventAttackerZoneChanges);
}

QList<Server_Card *> TriggerEventRecord::eventBlockerPtrs() const
{
    return sameObjects(eventBlockers, eventBlockerZoneChanges);
}

QList<Server_Card *> TriggerEventRecord::eventSourcePtrs() const
{
    return sameObjects(eventSources, eventSourceZoneChanges);
}

QList<Server_Card *> TriggerEventRecord::remainingEventSources() const
{
    QList<Server_Card *> result;
    for (int i = 0; i < eventSources.size(); ++i) {
        result += sameObjects({eventSources[i]}, {eventSourceZoneChanges.value(i, -1)});
    }
    return result;
}

QList<Server_Card *> TriggerEventRecord::eventTargetPtrs() const
{
    return sameObjects(eventTargets, eventTargetZoneChanges);
}
