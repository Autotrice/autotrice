// Server_Card per-card rules members kept out of server_card.h.

#include "server_card.h"
#include "server_trigger_event.h"

void Server_Card::undoLoyaltyAct(int prevEpoch)
{
    if (rules.loyaltyPaidCount > 1) {
        --rules.loyaltyPaidCount;
    } else {
        rules.loyaltyPaidEpoch = prevEpoch;
        rules.loyaltyPaidCount = 0;
    }
}

int Server_Card::getActivationCount(int abilityIndex, int epoch) const
{
    if (epoch == CardRulesState::kGameEpoch) {
        return rules.gameActivationCounts.value(abilityIndex, 0);
    }
    return rules.activationEpoch == epoch ? rules.activationCounts.value(abilityIndex, 0) : 0;
}

void Server_Card::addActivation(int abilityIndex, int epoch, int delta)
{
    if (epoch == CardRulesState::kGameEpoch) {
        const int now = qMax(0, rules.gameActivationCounts.value(abilityIndex, 0) + delta);
        if (now == 0) {
            rules.gameActivationCounts.remove(abilityIndex);
        } else {
            rules.gameActivationCounts.insert(abilityIndex, now);
        }
        return;
    }
    if (rules.activationEpoch != epoch) {
        rules.activationEpoch = epoch;
        rules.activationCounts.clear();
    }
    const int now = qMax(0, rules.activationCounts.value(abilityIndex, 0) + delta);
    if (now == 0) {
        rules.activationCounts.remove(abilityIndex);
    } else {
        rules.activationCounts.insert(abilityIndex, now);
    }
}

void Server_Card::setRandomChoiceOffer(int offerNumber, const QStringList &keys)
{
    while (rules.randomChoiceOffers.size() <= offerNumber) {
        rules.randomChoiceOffers.append(QStringList());
    }
    rules.randomChoiceOffers[offerNumber] = keys;
}

void Server_Card::reopenExtraCostChoice()
{
    rules.extraCostChoice = -1;
    rules.bargained = -1;
    rules.teamwork = -1;
    rules.castModes.clear();
    rules.castModesChosen = false;
}

void Server_Card::setEnchantedGraveHost(int cardId, int ownerId, int zoneChanges, quintptr hostObject)
{
    enchantedGraveCardId = cardId;
    enchantedGraveOwnerId = ownerId;
    enchantedGraveZoneChanges = cardId >= 0 ? zoneChanges : -1;
    enchantedGraveHostObject = cardId >= 0 ? hostObject : 0;
}

Server_Card *Server_Card::departedAttachedToAt(int zoneChangesThen) const
{
    auto *host = static_cast<Server_Card *>(rules.departedAttachedTo.data());
    if (!host || zoneChangesThen < 0 || rules.departedAttachedToZoneChanges != zoneChangesThen ||
        host->getZoneChanges() != rules.departedAttachedToHostZoneChanges) {
        return nullptr;
    }
    return host;
}

void Server_Card::setTempCopy(const QString &beforeCopyOf,
                              const CardRulesState::CopyMods &beforeMods,
                              const QString &beforeNote,
                              const serverrules::Duration &duration)
{
    rules.tempCopy = true;
    rules.tempCopyDuration = duration;
    rules.tempBeforeCopyOf = beforeCopyOf;
    rules.tempBeforeMods = beforeMods;
    rules.tempBeforeNote = beforeNote;
}

void Server_Card::clearTempCopy()
{
    rules.tempCopy = false;
    rules.tempCopyDuration = {};
    rules.tempBeforeCopyOf.clear();
    rules.tempBeforeMods = {};
    rules.tempBeforeNote.clear();
}

CardOfferState &Server_Card::offerMut()
{
    if (!offer_) {
        offer_ = std::make_unique<CardOfferState>();
    }
    return *offer_;
}

const CardOfferState &Server_Card::offer() const
{
    static const CardOfferState empty;
    return offer_ ? *offer_ : empty;
}

bool Server_Card::isOfferedTrigger() const
{
    return offer().offeredTrigger >= 0 || offer().offeredAbility >= 0;
}

bool Server_Card::isOfferedAbility() const
{
    return offer().offeredAbility >= 0;
}

int Server_Card::getRiderActivationIndex() const
{
    return offer().riderActivationIndex;
}

void Server_Card::setRiderActivationIndex(int index)
{
    offerMut().riderActivationIndex = index;
}

int Server_Card::getOfferedAbility() const
{
    return offer().offeredAbility;
}

const QStringList &Server_Card::getOfferedActivationKinds() const
{
    return offer().offeredActivationKinds;
}

void Server_Card::setOfferedActivationKinds(const QStringList &kinds)
{
    offerMut().offeredActivationKinds = kinds;
}

int Server_Card::getOfferedTrigger() const
{
    return offer().offeredTrigger;
}

const QString &Server_Card::getOfferedTriggerSvar() const
{
    return offer().offeredTriggerSvar;
}

void Server_Card::setOfferedTriggerSvar(const QString &svar)
{
    offerMut().offeredTriggerSvar = svar;
}

int Server_Card::getOfferedChosenPlayerId() const
{
    return offer().offeredChosenPlayerId;
}

void Server_Card::setOfferedChosenPlayerId(int id)
{
    offerMut().offeredChosenPlayerId = id;
}

bool Server_Card::getOfferedCantCopy() const
{
    return offer().offeredCantCopy;
}

void Server_Card::setOfferedCantCopy(bool value)
{
    offerMut().offeredCantCopy = value;
}

Server_Card *Server_Card::getOfferedTriggerSource() const
{
    return static_cast<Server_Card *>(offer().offeredTriggerSource.data());
}

Server_Card *Server_Card::getOriginalHost() const
{
    return static_cast<Server_Card *>(offer().originalHost.data());
}

void Server_Card::setOriginalHost(Server_Card *host)
{
    offerMut().originalHost = host;
}

const TriggerEventRecord &Server_Card::getOfferedEvent() const
{
    return offer().offeredEvent;
}

void Server_Card::setOfferedEvent(const TriggerEventRecord &event)
{
    offerMut().offeredEvent = event;
}

const TriggerEventRecord &Server_Card::getSpawnerEvent() const
{
    return offer().spawnerEvent;
}

bool Server_Card::hasSpawnerEvent() const
{
    return offer().spawnerEventSet;
}

int Server_Card::getOfferCount() const
{
    return 1 + int(offer().offeredQueue.size());
}

const QList<OfferedMember> &Server_Card::getOfferedQueue() const
{
    return offer().offeredQueue;
}

void Server_Card::appendOfferedMember(const OfferedMember &member)
{
    offerMut().offeredQueue.append(member);
}

int Server_Card::getOfferedEventPlayer() const
{
    return offer().offeredEvent.player;
}

void Server_Card::setOfferedEventPlayer(int playerId)
{
    offerMut().offeredEvent.player = playerId;
}

int Server_Card::getOfferedEventCmc() const
{
    return offer().offeredEvent.cmc;
}

void Server_Card::setOfferedEventCmc(int cmc)
{
    offerMut().offeredEvent.cmc = cmc;
}

int Server_Card::getOfferedEventOwner() const
{
    return offer().offeredEvent.owner;
}

void Server_Card::setOfferedEventOwner(int playerId)
{
    offerMut().offeredEvent.owner = playerId;
}

int Server_Card::getOfferedEventAmount() const
{
    return offer().offeredEvent.amount;
}

void Server_Card::setOfferedEventAmount(int amount)
{
    offerMut().offeredEvent.amount = amount;
}

int Server_Card::getOfferedEventScryBottom() const
{
    return offer().offeredEvent.scryBottom;
}

void Server_Card::setOfferedEventScryBottom(int bottom)
{
    offerMut().offeredEvent.scryBottom = bottom;
}

int Server_Card::getOfferedEventRememberedAmount() const
{
    return offer().offeredEvent.rememberedAmount;
}

void Server_Card::setOfferedEventRememberedAmount(int amount)
{
    offerMut().offeredEvent.rememberedAmount = amount;
}

int Server_Card::getOfferedEventOpponentsAttacked() const
{
    return offer().offeredEvent.opponentsAttacked;
}

Server_Card *Server_Card::getOfferedEventCard() const
{
    return offer().offeredEvent.cardPtr();
}

void Server_Card::setOfferedEventCard(Server_Card *card)
{
    offerMut().offeredEvent.card = card;
}

Server_Card *Server_Card::getOfferedEventSpell() const
{
    return offer().offeredEvent.spellPtr();
}

void Server_Card::setOfferedEventSpell(Server_Card *card)
{
    offerMut().offeredEvent.spell = card;
}

Server_Card *Server_Card::getOfferedEventSourceSa() const
{
    return offer().offeredEvent.sourceSaPtr();
}

void Server_Card::setOfferedEventSourceSa(Server_Card *card)
{
    offerMut().offeredEvent.sourceSa = card;
}

OfferedMember Server_Card::currentOfferedMember() const
{
    return {offer().offeredEvent,           offer().offeredTriggerSource,     rules.xPaid,
            offer().offeredOriginId,        offer().offeredChosenPlayerId,    rules.offeredChosenNumber,
            rules.offeredSourceZoneChanges, rules.offeredSourceOnBattlefield, rules.offeredSourceSerial};
}

bool Server_Card::advanceOfferedMember()
{
    if (offer().offeredQueue.isEmpty()) {
        return false;
    }
    const OfferedMember next = offerMut().offeredQueue.takeFirst();
    offerMut().offeredEvent = next.event;
    offerMut().offeredTriggerSource = next.source;
    rules.offeredSourceZoneChanges = next.sourceZoneChanges;
    rules.offeredSourceOnBattlefield = next.sourceOnBattlefield;
    rules.offeredSourceSerial = next.sourceSerial;
    rules.offeredChosenNumber = next.chosenNumber;
    rules.xPaid = next.xPaid;
    offerMut().offeredOriginId = next.originId;
    offerMut().offeredChosenPlayerId = next.chosenPlayerId;
    return true;
}

void Server_Card::restoreOfferedMember(const OfferedMember &member)
{
    offerMut().offeredQueue.prepend(currentOfferedMember());
    offerMut().offeredEvent = member.event;
    offerMut().offeredTriggerSource = member.source;
    rules.offeredSourceZoneChanges = member.sourceZoneChanges;
    rules.offeredSourceOnBattlefield = member.sourceOnBattlefield;
    rules.offeredSourceSerial = member.sourceSerial;
    rules.offeredChosenNumber = member.chosenNumber;
    rules.xPaid = member.xPaid;
    offerMut().offeredOriginId = member.originId;
    offerMut().offeredChosenPlayerId = member.chosenPlayerId;
}

void Server_Card::absorbOfferedMembers(const Server_Card &other)
{
    OfferedMember current = other.currentOfferedMember();
    if (current.originId < 0) {
        current.originId = other.id;
    }
    offerMut().offeredQueue.append(current);
    for (OfferedMember member : other.offer().offeredQueue) {
        if (member.originId < 0) {
            member.originId = other.id;
        }
        offerMut().offeredQueue.append(member);
    }
}

bool Server_Card::hasMergedOfferMembers() const
{
    if (offer().offeredOriginId >= 0) {
        return true;
    }
    for (const OfferedMember &member : offer().offeredQueue) {
        if (member.originId >= 0) {
            return true;
        }
    }
    return false;
}

bool Server_Card::dropOfferedMembersOf(int originId, QList<OfferedMember> &removed)
{
    const auto originOf = [this](int origin) { return origin < 0 ? id : origin; };
    QList<OfferedMember> kept;
    for (const OfferedMember &member : offerMut().offeredQueue) {
        (originOf(member.originId) == originId ? removed : kept).append(member);
    }
    offerMut().offeredQueue = kept;
    if (originOf(offer().offeredOriginId) == originId) {
        removed.prepend(currentOfferedMember());
        return advanceOfferedMember();
    }
    return true;
}

bool Server_Card::noteEffectsReported(const QString &eotBuffs,
                                      const QStringList &grantedKeywords,
                                      const QStringList &goadedBy,
                                      bool mustAttack)
{
    if (rules.eotBuffsReported == eotBuffs && rules.grantedKeywordsReported == grantedKeywords &&
        rules.attackGoadedByReported == goadedBy && rules.attackMustAttackReported == mustAttack) {
        return false;
    }
    rules.eotBuffsReported = eotBuffs;
    rules.grantedKeywordsReported = grantedKeywords;
    rules.attackGoadedByReported = goadedBy;
    rules.attackMustAttackReported = mustAttack;
    return true;
}

bool Server_Card::noteManaReported(const ManaSummary &mana)
{
    if (rules.manaReportedValid && rules.manaReported == mana) {
        return false;
    }
    rules.manaReported = mana;
    rules.manaReportedValid = true;
    return true;
}

Server_Card *Server_Card::setStashedCard(Server_Card *card)
{
    // setStashedCard should only be called on creation of a new card, so
    // there should never be an already existing stashed card.
    Q_ASSERT(!stashedCard);

    // Stashed cards can't themselves have stashed cards, and tokens can't
    // be stashed.
    if (card->stashedCard || card->getDestroyOnZoneChange()) {
        stashedCard = card->takeStashedCard();
        return card;
    }
    stashedCard = card;
    return nullptr;
}
