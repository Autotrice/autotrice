#include "server_life_statics.h"

#include "../server.h"
#include "../server_room.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

namespace
{

bool locked(const Server_Player *player, bool gain)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return false;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return false;
    }
    BoardEvalScope evalScope(game, *library);
    const auto covers = [player, gain](const rules::ScriptAbility &ability, const Server_Player *controller) {
        const rules::LifeStatic lock = rules::LifeStatic::parse(ability);
        if (!lock.supported() || !(gain ? lock.stopsGain : lock.stopsLoss)) {
            return false;
        }
        return lock.players == rules::LifeStatic::Everyone ||
               (lock.players == rules::LifeStatic::You) == (controller == player);
    };
    for (const Server_Player *controller : livePlayers(game)) {
        const Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            if (card->getFaceDown() || !exists(card)) {
                continue;
            }
            const rules::CardFace *printed = printedFaceOf(*library, card);
            if (!printed || printed->statics.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(*library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (covers(ability, controller)) {
                    return true;
                }
            }
        }
    }
    for (const EffectStaticSource &source : effectStaticSources(game, *library)) {
        if (covers(source.ability, source.controller)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool canGainLife(const Server_Player *player)
{
    return !locked(player, true);
}

bool canLoseLife(const Server_Player *player)
{
    return !locked(player, false);
}

int payableLife(const Server_Player *player)
{
    return canLoseLife(player) ? player->getLifeTotal() : 0;
}

} // namespace serverrules
