#include "server_exile_by.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace exileby
{

std::optional<Link> linkOf(Server_Game *game, const Server_Card *card)
{
    if (!game || !card || !game->getAutomateCardEffects() || !card->getZone() ||
        card->getZone()->getName() != ZoneNames::EXILE) {
        return std::nullopt;
    }
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if ((!entry.exileLink && !entry.exiledWith) || entry.remembered.isEmpty() ||
            !serverrules::isRememberedCard(entry.remembered.first(), card)) {
            continue;
        }
        // sourceCard is a raw pointer and may already be deleted (a host that left, or a token that ceased to exist):
        // look the object up while it is live, and skip a recorded source whose object is gone.
        const bool deleted = entry.sourceRecorded && entry.sourceObject.isNull();
        const Server_Card *host = deleted ? nullptr : serverrules::findEffectSource(game, entry);
        const Server_CardZone *zone = host ? host->getZone() : nullptr;
        // A host that left the battlefield (even to return as a new object) no longer holds the card.
        if (!zone || zone->getName() != ZoneNames::TABLE || !zone->getPlayer() ||
            (entry.sourceZoneChanges >= 0 && host->getZoneChanges() != entry.sourceZoneChanges)) {
            continue;
        }
        Link link;
        link.playerId = zone->getPlayer()->getPlayerId();
        link.cardId = host->getId();
        link.untilLeaves = entry.exileLink;
        return link;
    }
    return std::nullopt;
}

QString attrValue(const std::optional<Link> &link)
{
    if (!link) {
        return QString();
    }
    return QStringLiteral("%1:%2:%3").arg(link->playerId).arg(link->cardId).arg(link->untilLeaves ? 1 : 0);
}

void sync(Server_Game *game, GameEventStorage &ges)
{
    for (Server_Player *player : serverrules::livePlayers(game)) {
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        if (!exile) {
            continue;
        }
        for (Server_Card *card : exile->getCards()) {
            const QString value = attrValue(linkOf(game, card));
            if (value == card->getExiledByReported()) {
                continue;
            }
            card->setExiledByReported(value);
            const std::optional<Link> link = linkOf(game, card);
            Event_SetCardAttr event;
            event.set_zone_name(ZoneNames::EXILE);
            event.set_card_id(card->getId());
            event.set_attribute(AttrExiledBy);
            event.set_attr_value(value.toStdString());
            event.set_exiled_by_player_id(link ? link->playerId : -1);
            event.set_exiled_by_card_id(link ? link->cardId : -1);
            event.set_exiled_until_leaves(link && link->untilLeaves);
            ges.enqueueGameEvent(event, player->getPlayerId());
        }
    }
}

} // namespace exileby
