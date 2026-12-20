#include "server_top_card_statics.h"

#include "../server.h"
#include "../server_room.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QHash>
#include <libcockatrice/protocol/pb/event_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/event_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

rules::Match topCardOfLibraryMatches(const rules::CardScriptLibrary &library,
                                     const Server_Player *player,
                                     const rules::ValidSelector &selector)
{
    if (!player) {
        return rules::Match::Unknown;
    }
    const Server_CardZone *deck = player->getZones().value(ZoneNames::DECK, nullptr);
    if (!deck || deck->getCards().isEmpty()) {
        return rules::Match::No; // no top card: "as long as the top card is ..." does not hold
    }
    const Server_Card *top = deck->getCards().first();
    if (top->getFaceDown()) {
        return rules::Match::Unknown; // a face-down card's types and text are hidden
    }
    // The top card of your library is yours (its owner's); it is not a battlefield permanent, so no control.
    rules::CardFacts facts = factsOf(library, top, true, false, false, nullptr);
    facts.ownerKnown = true;
    facts.youOwn = top->getZone() && top->getZone()->getPlayer() == player;
    return selector.matches(facts);
}

namespace
{
struct Wanted
{
    bool reveal = false;
    bool look = false;
};

/// The same events a draw sends for a library whose top card is shown (Server_AbstractPlayer::revealTopCardIfNeeded).
void showTopCard(Server_CardZone *zone, int ownerId, GameEventStorage &ges)
{
    if (zone->getCards().isEmpty()) {
        return;
    }
    if (zone->getAlwaysRevealTopCard()) {
        Event_RevealCards reveal;
        reveal.set_zone_name(zone->getName().toStdString());
        reveal.add_card_id(0);
        zone->getCards().first()->getInfo(reveal.add_cards());
        ges.enqueueGameEvent(reveal, ownerId);
        return;
    }
    if (zone->getAlwaysLookAtTopCard()) {
        Event_DumpZone dump;
        dump.set_zone_owner_id(ownerId);
        dump.set_zone_name(zone->getName().toStdString());
        dump.set_number_cards(1);
        ges.enqueueGameEvent(dump, ownerId, GameEventStorageItem::SendToOthers, ownerId);

        Event_RevealCards reveal;
        reveal.set_zone_name(zone->getName().toStdString());
        reveal.set_number_of_cards(1);
        reveal.add_card_id(0);
        zone->getCards().first()->getInfo(reveal.add_cards());
        ges.enqueueGameEvent(reveal, ownerId, GameEventStorageItem::SendToPrivate, ownerId);
    }
}
} // namespace

void applyTopCardStatics(Server_Game *game, GameEventStorage &ges, bool resend)
{
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    const bool active = library && game->getAutomateCardEffects() && game->getGameStarted();
    const QList<Server_Player *> players = livePlayers(game);

    QHash<int, Wanted> wanted; // by library owner
    if (active) {
        BoardEvalScope evalScope(game, *library);
        auto scanHost = [&](Server_Player *controller, const Server_Card *host, const rules::CardFace *printed) {
            if (!printed || printed->statics.isEmpty()) {
                return;
            }
            const rules::CardFace *face = faceOf(*library, host);
            if (!face) {
                return;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                const rules::LookTopStatic spec = rules::LookTopStatic::parse(ability);
                // Only a look at a library is about the library's top card; a look at exiled cards (marking
                // them visible to their player) is handled by the play-permission listing.
                if (!spec.isSupported() || spec.zone != QLatin1String("Library")) {
                    continue;
                }
                for (Server_Player *owner : players) {
                    if (!spec.allLibraries && owner != controller) {
                        continue;
                    }
                    Wanted &w = wanted[owner->getPlayerId()];
                    (spec.show == rules::LookTopStatic::Show::Reveal ? w.reveal : w.look) = true;
                }
            }
        };
        if (BoardEvalCache *cache = activeEvalCache(game, *library)) {
            ensureStaticIndex(*cache);
            for (const BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                scanHost(ref.player, ref.card, ref.printedFace);
            }
        } else {
            for (Server_Player *controller : players) {
                for (const Server_Card *host : permanentsOf(controller)) {
                    if (host->getFaceDown() || host->isOfferedTrigger()) {
                        continue;
                    }
                    scanHost(controller, host, printedFaceOf(*library, host));
                }
            }
        }
    }

    // Every player, conceded ones too, so a flag a static set is cleared once it stops applying.
    bool anyTopCardChanged = false;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *owner = qobject_cast<Server_Player *>(each);
        if (!owner) {
            continue;
        }
        Server_CardZone *deck = owner->getZones().value(ZoneNames::DECK, nullptr);
        if (!deck) {
            continue;
        }
        const Wanted w = wanted.value(owner->getPlayerId());
        const bool revealBefore = deck->getAlwaysRevealTopCard();
        const bool lookBefore = deck->getAlwaysLookAtTopCard();
        deck->setStaticTopCard(w.reveal, w.look);
        const bool revealChanged = deck->getAlwaysRevealTopCard() != revealBefore || (resend && w.reveal);
        const bool lookChanged = deck->getAlwaysLookAtTopCard() != lookBefore || (resend && w.look);
        if (!revealChanged && !lookChanged) {
            continue;
        }
        anyTopCardChanged = true;
        Event_ChangeZoneProperties event;
        event.set_zone_name(deck->getName().toStdString());
        if (revealChanged) {
            event.set_always_reveal_top_card(deck->getAlwaysRevealTopCard());
        }
        if (lookChanged) {
            event.set_always_look_at_top_card(deck->getAlwaysLookAtTopCard());
        }
        ges.enqueueGameEvent(event, owner->getPlayerId());
        showTopCard(deck, owner->getPlayerId(), ges);
    }
    if (anyTopCardChanged) {
        invalidateActiveEvalCache(game);
    }
}

} // namespace serverrules
