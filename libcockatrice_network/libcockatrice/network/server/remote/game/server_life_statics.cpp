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
#include <libcockatrice/rules/parsed_specs.h>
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
    const auto covers = [player, lock, payment](const rules::ScriptAbility &ability, const rules::CardFace *face,
                                                const Server_Player *controller, const Server_Card *source,
                                                const EffectStaticSource *effect) {
        const rules::LifeStatic spec =
            face ? rules::cachedLifeStatic(*face, ability) : rules::LifeStatic::parse(ability);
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
    // The scope's static index lists every face-up permanent printing a static line (#4654).
    if (const BoardEvalCache *index = scopeStaticIndex(game, *library)) {
        for (const BoardEvalCache::StaticCardRef &ref : index->cardsWithStatics) {
            // The index only narrows which cards are looked at; each is rechecked as the full scan did.
            if (ref.card->getFaceDown() || !exists(ref.card)) {
                continue;
            }
            const rules::CardFace *face = faceOf(*library, ref.card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (covers(ability, face, ref.player, ref.card, nullptr)) {
                    return true;
                }
            }
        }
    }
    for (const EffectStaticSource &source : effectStaticSources(game, *library)) {
        if (covers(source.ability, source.face, source.controller, source.card, &source)) {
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
