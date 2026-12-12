#include "server_mutators.h"

#include "server_abstract_player.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_life_statics.h"
#include "server_player.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace mutators
{

bool setCardTapped(Server_AbstractPlayer *player,
                   GameEventStorage &ges,
                   Server_Card *card,
                   bool tapped,
                   bool raiseTrigger,
                   ResolveUndoStep *undo)
{
    if (!card) {
        return false;
    }
    const bool before = card->getTapped();
    player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                              tapped ? QStringLiteral("1") : QStringLiteral("0"));
    const bool changed = card->getTapped() != before;
    if (!changed) {
        return false;
    }
    if (undo) {
        undo->cardId = card->getId();
        undo->tappedBefore = before;
    }
    Server_Game *game = player->getGame();
    if (raiseTrigger && game->getAutomateCardEffects() && !card->getFaceDown() && !card->isOfferedTrigger()) {
        game->noteCardEvent(card->getTapped() ? rules::TriggerSpec::Event::Taps : rules::TriggerSpec::Event::Untaps,
                            card);
    }
    return true;
}

bool setCardTapped(Server_AbstractPlayer *player,
                   GameEventStorage &ges,
                   int cardId,
                   bool tapped,
                   bool raiseTrigger,
                   ResolveUndoStep *undo)
{
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    return setCardTapped(player, ges, table ? table->getCard(cardId) : nullptr, tapped, raiseTrigger, undo);
}

Response::ResponseCode moveCard(Server_AbstractPlayer *player,
                                GameEventStorage &ges,
                                Server_CardZone *startzone,
                                const QList<const CardToMove *> &cards,
                                Server_CardZone *targetzone,
                                int xCoord,
                                int yCoord,
                                bool fixFreeSpaces,
                                bool undoingDraw,
                                bool isReversed)
{
    return player->moveCard(ges, startzone, cards, targetzone, xCoord, yCoord, fixFreeSpaces, undoingDraw, isReversed);
}

bool setCardCounter(GameEventStorage &ges,
                    int ownerId,
                    Server_CardZone *zone,
                    Server_Card *card,
                    int counterId,
                    const QString &type,
                    int value,
                    ResolveUndoStep *undo,
                    bool raiseTrigger)
{
    const int before = card->getCounter(counterId);
    Event_SetCardCounter event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    const bool changed = type.isEmpty() ? card->setCounter(counterId, value, &event)
                                        : card->setCounterWithType(counterId, type, value, &event);
    if (!changed) {
        return false;
    }
    ges.enqueueGameEvent(event, ownerId);
    if (undo) {
        undo->cardId = card->getId();
        undo->counterId = counterId;
        undo->counterType = type;
        undo->delta = card->getCounter(counterId) - before;
    }
    auto *owner = zone->getPlayer();
    Server_Game *game = owner ? owner->getGame() : nullptr;
    if (raiseTrigger && game && game->getAutomateCardEffects() && card->getCounter(counterId) > before &&
        zone->getName() == QLatin1String(ZoneNames::TABLE) && !card->getFaceDown() && !card->isOfferedTrigger()) {
        QString kind = card->getCounterType(counterId);
        if (kind.isEmpty()) {
            kind = Server_Card::canonicalCounterType(counterId);
        }
        game->noteCardEvent(rules::TriggerSpec::Event::CounterAddedOnce, card, -1, nullptr, QString(), kind,
                            card->getCounter(counterId) - before); // TriggerCount$Amount
        // TRIGGER-MODES-5: Mode$ CounterAdded fires once per counter; each carries the running count of that kind.
        const int added = qMin(card->getCounter(counterId) - before, 50);
        for (int i = 1; i <= added; ++i) {
            game->noteCardEvent(rules::TriggerSpec::Event::CounterAdded, card, -1, nullptr, QString(), kind,
                                before + i);
        }
    }
    return true;
}

bool setCardCounterByType(GameEventStorage &ges,
                          int ownerId,
                          Server_CardZone *zone,
                          Server_Card *card,
                          const QString &type,
                          int value,
                          ResolveUndoStep *undo,
                          bool raiseTrigger)
{
    const int id = card->counterIdForType(type);
    if (id < 0) {
        return false;
    }
    return setCardCounter(ges, ownerId, zone, card, id, Server_Card::normalizeCounterType(type), value, undo,
                          raiseTrigger);
}

Response::ResponseCode
setCardDamage(Server_AbstractPlayer *player, GameEventStorage &ges, int cardId, int value, ResolveUndoStep *undo)
{
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
    const Server_Card *card = table ? table->getCard(cardId) : nullptr;
    const int before = card ? card->getDamage() : 0;
    const Response::ResponseCode response = player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE,
                                                                      cardId, AttrDamage, QString::number(value));
    if (undo && card && card->getDamage() != before) {
        undo->cardId = cardId;
        undo->delta = card->getDamage() - before;
    }
    return response;
}

void changeLife(Server_Player *player, GameEventStorage &ges, int delta, ResolveUndoStep *undo)
{
    // CANT-CHANGE-LIFE: forward changes only. Undo calls Server_Player::changeLife, which nothing locks.
    if ((delta > 0 && !serverrules::canGainLife(player)) || (delta < 0 && !serverrules::canLoseLife(player))) {
        delta = 0;
    }
    if (undo) {
        undo->kind = ResolveUndoStep::Life;
        undo->playerId = player->getPlayerId();
        undo->lifeDelta = delta;
    }
    player->changeLife(delta, ges);
}

} // namespace mutators
