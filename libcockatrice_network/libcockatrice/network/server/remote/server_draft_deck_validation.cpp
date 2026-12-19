#include "server_draft_deck_validation.h"

#include "game/server_game.h"
#include "game/server_player.h"
#include "server.h"
#include "server_prerelease_deck_validation.h"
#include "server_prerelease_pools.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/deck_list/tree/deck_list_card_node.h>
#include <libcockatrice/protocol/pb/response_deck_validation.pb.h>

Response::ResponseCode
Server_DraftDeckValidation::validate(Server_Game *game, Server_Player *player, DeckList *deck, ResponseContainer &rc)
{
    const QString userName = QString::fromStdString(player->getUserInfo()->name());
    Server_PrereleasePools &pools = game->getRoom()->getServer()->getPrereleasePools();
    QList<PrereleasePoolCard> pool;
    const Server_PrereleasePools::Status status = pools.fetch(eventId, userName, userName, pool);

    QStringList found;
    if (status != Server_PrereleasePools::Status::Ok) {
        found << QStringLiteral("Your drafted pool isn't on the server. Finish the draft before choosing a deck.");
    } else {
        // Pool membership, basics and the 40-card minimum.
        found = Server_PrereleaseDeckValidation::problems(*deck, pool);
        if (commander) {
            int mainCount = 0;
            for (const DecklistCardNode *node : deck->getCardNodes({DECK_ZONE_MAIN})) {
                mainCount += node->getNumber();
            }
            if (mainCount < kMinCommanderMainDeck) {
                found << QStringLiteral("The main deck has %1 cards; a Commander draft deck needs at least %2.")
                             .arg(mainCount)
                             .arg(kMinCommanderMainDeck);
            }
            bool hasCommander = false;
            for (const DecklistCardNode *node : deck->getCardNodes({DECK_ZONE_MAIN, DECK_ZONE_SIDE})) {
                if (node->isCommander()) {
                    hasCommander = true;
                    break;
                }
            }
            if (!hasCommander) {
                found << QStringLiteral("Designate a commander for your draft deck.");
            }
        }
    }
    if (found.isEmpty()) {
        return Response::RespOk;
    }
    auto *response = new Response_DeckValidation;
    for (const QString &problem : found) {
        response->add_problems(problem.toStdString());
    }
    rc.setResponseExtension(response);
    return Response::RespContextError;
}
