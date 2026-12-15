#include "server_phasing.h"

#include "server_arrow.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_player.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

void send(GameEventStorage &ges, const Server_Card *card, bool phasedOut)
{
    const Server_CardZone *zone = card->getZone();
    if (!zone || !zone->getPlayer()) {
        return;
    }
    Event_SetCardAttr event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    event.set_attribute(AttrPhasedOut);
    event.set_attr_value(phasedOut ? "1" : "0");
    ges.enqueueGameEvent(event, zone->getPlayer()->getPlayerId());
}

// CR 702.26b: a phased-out permanent is treated as though it does not exist, so arrows to or from it are removed.
void clearArrows(GameEventStorage &ges, Server_Card *card)
{
    const Server_CardZone *zone = card->getZone();
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (!game) {
        return;
    }
    for (auto *player : game->getPlayers()) {
        QList<int> ids;
        for (Server_Arrow *a : player->getArrows()) {
            if (a->getStartCard() == card || qobject_cast<Server_Card *>(a->getTargetItem()) == card) {
                ids.append(a->getId());
                // FIZZLE-SINGLE-TARGET: a target that was legal and phased out is vanished for stack spells.
                if (a->getTargetItem() == card && a->getStartCard() != card &&
                    a->getDrawnLegality() == Server_Arrow::DrawnLegality::Legal && a->getStartCard() &&
                    a->getStartCard()->getZone() && a->getStartCard()->getZone()->getName() == ZoneNames::STACK) {
                    a->getStartCard()->setVanishedTargets(a->getStartCard()->getVanishedTargets() + 1);
                }
            }
        }
        for (int id : ids) {
            Event_DeleteArrow event;
            event.set_arrow_id(id);
            ges.enqueueGameEvent(event, player->getPlayerId());
            player->deleteArrow(id);
        }
    }
}

void out(GameEventStorage &ges,
         Server_Card *card,
         bool indirectly,
         const QSet<Server_Card *> &direct,
         QList<Server_Card *> &changed)
{
    card->setPhasedOut(true, indirectly);
    changed.append(card);
    send(ges, card, true);
    clearArrows(ges, card);
    // CR 702.26b/702.26d: a permanent that phases in is a new object, so what it kept imprinted is forgotten.
    card->setImprintedCards({});
    for (Server_Card *attached : card->getAttachedCards()) {
        if (!attached->getPhasedOut() && !direct.contains(attached)) {
            out(ges, attached, true, direct, changed);
        }
    }
}

void in(GameEventStorage &ges, Server_Card *card, QList<Server_Card *> &changed)
{
    card->setPhasedOut(false);
    changed.append(card);
    send(ges, card, false);
    for (Server_Card *attached : card->getAttachedCards()) {
        if (attached->getPhasedOutIndirectly()) {
            in(ges, attached, changed);
        }
    }
}

} // namespace

namespace phasing
{

QList<Server_Card *> phaseOut(GameEventStorage &ges, Server_Card *card, const QSet<Server_Card *> &direct)
{
    QList<Server_Card *> changed;
    if (card && !card->getPhasedOut()) {
        out(ges, card, false, direct, changed);
    }
    return changed;
}

QList<Server_Card *> phaseIn(GameEventStorage &ges, Server_Card *card)
{
    QList<Server_Card *> changed;
    if (card && card->getPhasedOut()) {
        in(ges, card, changed);
    }
    return changed;
}

QList<Server_Card *> setByHand(GameEventStorage &ges, Server_Card *card, bool phase)
{
    if (!card || card->getPhasedOut() == phase) {
        return {};
    }
    return phase ? phaseOut(ges, card) : phaseIn(ges, card);
}

int phaseInForPlayer(Server_Game *game, Server_Player *player, GameEventStorage &ges)
{
    Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table) {
        return 0;
    }
    QList<Server_Card *> changed;
    const QList<Server_Card *> cards = table->getCards();
    for (Server_Card *card : cards) {
        if (!card->getPhasedOut()) {
            continue;
        }
        if (card->getPhasedOutIndirectly()) {
            const Server_Card *host = card->getParentCard();
            if (host && host->getPhasedOut()) {
                continue; // phases in with its host
            }
            card->setPhasedOut(true, false); // its host is gone: it phases in on its own
        }
        if (card->getPhasedOut()) { // may have been phased in already as an attachment of an earlier card
            in(ges, card, changed);
        }
    }
    if (!changed.isEmpty()) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::PHASED_IN);
        notice.set_card_name(changed.first()->getName().toStdString());
        notice.set_value(static_cast<int>(changed.size()) - 1);
        ges.enqueueGameEvent(notice, player->getPlayerId());
        Q_UNUSED(game);
    }
    return static_cast<int>(changed.size());
}

} // namespace phasing
