#include "server_draft_deck_validation.h"

#include "game/server_game.h"
#include "game/server_player.h"
#include "server.h"
#include "server_prerelease_deck_validation.h"
#include "server_prerelease_pools.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <libcockatrice/deck_list/deck_list.h>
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
    } else if (commander) {
        // The same pool-built Commander check as sealed, relaxed for a draft: 60 cards, duplicates allowed.
        found = Server_PrereleaseDeckValidation::problems(
            *deck, pool,
            Server_PrereleaseDeckValidation::DeckRules{
                .commander = true, .singleton = false, .deckSize = kMinCommanderMainDeck});
    } else {
        // Pool membership, basics and the 40-card minimum.
        found = Server_PrereleaseDeckValidation::problems(*deck, pool);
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
