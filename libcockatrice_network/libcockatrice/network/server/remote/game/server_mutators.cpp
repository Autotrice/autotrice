#include "server_mutators.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effects/life_replace.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_player.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>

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
    serverrules::invalidateActiveEvalCache(game);
    if (raiseTrigger && game->getAutomateCardEffects() && !card->getFaceDown() && !card->isOfferedTrigger()) {
        game->noteCardEvent(card->getTapped() ? rules::TriggerSpec::Event::Taps : rules::TriggerSpec::Event::Untaps,
                            card, player->getPlayerId()); // the player who tapped or untapped it (ValidPlayer$)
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
    const Response::ResponseCode response =
        player->moveCard(ges, startzone, cards, targetzone, xCoord, yCoord, fixFreeSpaces, undoingDraw, isReversed);
    if (response == Response::RespOk) {
        serverrules::invalidateActiveEvalCache(player->getGame());
    }
    return response;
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
    // The kind is read first: a counter taken down to nothing forgets its name.
    QString kindBefore = card->getCounterType(counterId);
    if (kindBefore.isEmpty()) {
        kindBefore = Server_Card::canonicalCounterType(counterId);
    }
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
    serverrules::invalidateActiveEvalCache(game);
    if (raiseTrigger && game && game->getAutomateCardEffects() && card->getCounter(counterId) > before &&
        zone->getName() == QLatin1String(ZoneNames::TABLE) && !card->getFaceDown() && !card->isOfferedTrigger()) {
        QString kind = card->getCounterType(counterId);
        if (kind.isEmpty()) {
            kind = Server_Card::canonicalCounterType(counterId);
        }
        game->noteCardEvent(rules::TriggerSpec::Event::CounterAddedOnce, card, ownerId, nullptr, QString(), kind,
                            card->getCounter(counterId) - before); // TriggerCount$Amount
        // TRIGGER-MODES-5: Mode$ CounterAdded fires once per counter; each carries the running count of that kind.
        const int added = qMin(card->getCounter(counterId) - before, 50);
        for (int i = 1; i <= added; ++i) {
            game->noteCardEvent(rules::TriggerSpec::Event::CounterAdded, card, ownerId, nullptr, QString(), kind,
                                before + i);
        }
    }
    // CounterRemovedOnce / CounterRemoved: the one place a counter comes off, so a removal paid as a cost (a mana
    // ability's SubCounter, a loyalty cost) counts too. A face-up exiled card (suspend's time counters) also notes it;
    // a face-down card, an offer, a copy (raiseTrigger false) and a permanent leaving (never through here) do not.
    if (raiseTrigger && game && game->getAutomateCardEffects() && card->getCounter(counterId) < before &&
        (zone->getName() == QLatin1String(ZoneNames::TABLE) || zone->getName() == QLatin1String(ZoneNames::EXILE)) &&
        !card->getFaceDown() && !card->isOfferedTrigger()) {
        const QString &kind = kindBefore;
        const int left = card->getCounter(counterId);
        game->noteCardEvent(rules::TriggerSpec::Event::CounterRemovedOnce, card, ownerId, nullptr, QString(), kind,
                            before - left); // TriggerCount$Amount
        // Mode$ CounterRemoved fires once per counter; each carries the count of that kind left after it.
        const int removed = qMin(before - left, 50);
        for (int i = 1; i <= removed; ++i) {
            game->noteCardEvent(rules::TriggerSpec::Event::CounterRemoved, card, ownerId, nullptr, QString(), kind,
                                before - i);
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
    if (response == Response::RespOk) {
        serverrules::invalidateActiveEvalCache(player->getGame());
    }
    if (undo && card && card->getDamage() != before) {
        undo->cardId = cardId;
        undo->delta = card->getDamage() - before;
    }
    return response;
}

void changeLife(Server_Player *player,
                GameEventStorage &ges,
                int delta,
                QList<ResolveUndoStep> *undoSteps,
                bool isDamage)
{
    // CANT-CHANGE-LIFE: forward changes only. Undo calls Server_Player::changeLife, which nothing locks.
    if ((delta > 0 && !serverrules::canGainLife(player)) || (delta < 0 && !serverrules::canLoseLife(player))) {
        delta = 0;
    }
    // LIFE-GAIN-REPLACE: a gain (also SetLife / ExchangeLife upwards, CR 119.5) goes through the "plus N" and "twice"
    // lines; 0 and a locked gain were settled above and stay 0. The undo step keeps what really came.
    // S5c: a loss goes through the `LifeReduced` lines that limit it (Worship and the like), when it is damage.
    Server_Game *game = player->getGame();
    if (delta != 0 && game && game->getAutomateCardEffects() && game->getRoom() && game->getRoom()->getServer()) {
        if (const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary()) {
            QList<Server_Player *> all;
            for (Server_AbstractPlayer *other : game->getPlayers()) {
                if (auto *real = qobject_cast<Server_Player *>(other)) {
                    all.append(real);
                }
            }
            const Server_Card *unreadable = nullptr;
            const bool gain = delta > 0;
            int drawInstead = 0;
            if (gain) {
                delta = effectsupport::replacedLifeGain(*library, all, delta, player, &unreadable,
                                                        game->lifeLossCauseController, &drawInstead);
                if (drawInstead > 0) {
                    // Nefarious Lich: no life is gained; the player draws that many cards instead.
                    player->drawCardsWithUndo(ges, drawInstead, undoSteps);
                }
                if (delta < 0) {
                    // A GainLife line replaced the gain with a loss (Plague Drone, Tainted Remedy): the loss's own
                    // lines apply to it, and it can be locked like any loss.
                    delta = serverrules::canLoseLife(player)
                                ? -effectsupport::replacedLifeLoss(*library, all, -delta, player, false, &unreadable)
                                : 0;
                }
            } else {
                delta = -effectsupport::replacedLifeLoss(*library, all, -delta, player, isDamage, &unreadable);
            }
            if (unreadable) {
                // A line the server can't apply may change this change (combat lifelink never checked): say so.
                const QString what = gain ? QStringLiteral("gained") : QStringLiteral("lost");
                gaplog::noteResolveGap(
                    game, QStringLiteral("partial:life-replacement"), unreadable->getName(), {},
                    gain ? QStringLiteral("GainLife") : QStringLiteral("LifeReduced"),
                    QStringLiteral("a life replacement the server can't apply may change this change"),
                    QStringLiteral("changeLife"));
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_id(unreadable->getId());
                notice.set_card_name(effecthandlers::nameOf(unreadable).toStdString());
                notice.set_reason(QStringLiteral("%1 may change the life %2 %3; adjust the life total by hand")
                                      .arg(effecthandlers::nameOf(unreadable), player->getPlayerName(), what)
                                      .toStdString());
                ges.enqueueGameEvent(notice, player->getPlayerId());
            }
        }
    }
    // A forward gain (after replacements; damage is never one) offers LifeGained triggers once, however large (CR
    // 603.2, 119.9). Noted before the change so FirstTime$ sees the turn's earlier gains; the event also records the
    // history. Undo calls Server_Player::changeLife directly and offers nothing.
    // Only a gain that really lands counts: no life counter, or a counter already at its limit, gains nothing.
    int actualGain = 0;
    if (delta > 0 && !isDamage && game && player->hasLifeCounter()) {
        actualGain =
            int(std::min<long long>(delta, (long long)std::numeric_limits<int>::max() - player->getLifeTotal()));
    }
    const bool offersGain = actualGain > 0;
    if (offersGain) {
        game->notePlayerEvent(rules::TriggerSpec::Event::LifeGained, player->getPlayerId(), actualGain);
    }
    const int stepsBefore = undoSteps ? int(undoSteps->size()) : 0;
    int landed = 0;
    player->changeLife(delta, ges, !offersGain, false, &landed);
    if (undoSteps && landed != 0) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Life;
        step.playerId = player->getPlayerId();
        step.lifeDelta = landed;
        // A loss body this change set off appended its own steps while the life change was in progress: this step
        // happened first chronologically, so undo applies it last (after the body's changes are taken back).
        undoSteps->insert(std::min(stepsBefore, int(undoSteps->size())), step);
    }
    if (delta != 0) {
        serverrules::invalidateActiveEvalCache(game);
    }
}

} // namespace mutators
