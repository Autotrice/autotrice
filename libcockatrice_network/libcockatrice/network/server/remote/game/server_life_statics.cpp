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

enum class LifeLock
{
    Gain,
    Loss,
    Pay
};

bool locked(const Server_Player *player, LifeLock lock, rules::LifePayment payment = rules::LifePayment::Any)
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
    const auto covers = [player, lock, payment](const rules::ScriptAbility &ability, const Server_Player *controller,
                                                const Server_Card *source, const EffectStaticSource *effect) {
        const rules::LifeStatic spec = rules::LifeStatic::parse(ability);
        const bool stops = lock == LifeLock::Gain   ? spec.stopsGain
                           : lock == LifeLock::Loss ? spec.stopsLoss
                                                    : spec.stopsPay;
        if (!spec.supported() || !stops) {
            return false;
        }
        if (lock == LifeLock::Pay && !spec.stopsPayment(payment)) {
            return false;
        }
        if (spec.rememberedPlayer) {
            // `ValidPlayer$ Player.IsRemembered`: the players the hosting Effect remembered.
            return effect && effect->rememberedPlayers.contains(player->getPlayerId());
        }
        if (spec.enchantedBy) {
            // `ValidPlayer$ Player.EnchantedBy`: the player the source enchants (a Curse attached to a player).
            return source && source->getEnchantedPlayerId() == player->getPlayerId();
        }
        return spec.players == rules::LifeStatic::Everyone ||
               (spec.players == rules::LifeStatic::You) == (controller == player);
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
            const rules::CardFace *printed = textBoxFaceOf(*library, card);
            if (!printed || printed->statics.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(*library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (covers(ability, controller, card, nullptr)) {
                    return true;
                }
            }
        }
    }
    for (const EffectStaticSource &source : effectStaticSources(game, *library)) {
        if (covers(source.ability, source.controller, source.card, &source)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool canGainLife(const Server_Player *player)
{
    return !locked(player, LifeLock::Gain);
}

bool canLoseLife(const Server_Player *player)
{
    return !locked(player, LifeLock::Loss);
}

bool canPayLife(const Server_Player *player)
{
    return !locked(player, LifeLock::Pay);
}

int payableLife(const Server_Player *player, rules::LifePayment payment)
{
    return canLoseLife(player) && !locked(player, LifeLock::Pay, payment) ? player->getLifeTotal() : 0;
}

} // namespace serverrules
