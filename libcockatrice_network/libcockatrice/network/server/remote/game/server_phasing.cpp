#include "server_phasing.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_trigger_offers.h"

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

/// Phasing changes which permanents' statics are live, so the scope's static index is rebuilt (#4654).
void invalidateStaticIndex(const Server_Card *card)
{
    const Server_CardZone *zone = card->getZone();
    serverrules::invalidateActiveEvalCache(zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr);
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
                if (a->getTargetItem() == card && a->getStartCard() != card && a->getStartCard() &&
                    a->countsWhenTargetLeaves() && a->getStartCard()->getZone() &&
                    a->getStartCard()->getZone()->getName() == ZoneNames::STACK) {
                    serverrules::noteTargetVanished(game, a);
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

/// One card's facts for a phasing trigger event, and the player phasing it. The card stays on the battlefield
/// (phased out), so its facts are read like any permanent's.
void notePhasing(Server_Card *card, bool phasedOut)
{
    Server_CardZone *zone = card ? card->getZone() : nullptr;
    auto *player = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return;
    }
    TriggerEvent event;
    event.kind = phasedOut ? rules::TriggerSpec::Event::PhaseOut : rules::TriggerSpec::Event::PhaseIn;
    event.subject = card;
    event.subjectZoneChanges = card->getZoneChanges();
    serverrules::applyPublicIdentity(event, card);
    event.controllerId = player->getPlayerId();
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (library) {
        event.facts = serverrules::factsOf(*library, card, true);
    }
    game->noteTriggerEvent(event);
}

/// One batch event for `one or more permanents phase out`, covering every card phased out by one call. The trigger is
/// offered once per watcher (TriggerEventRule::Once::PerWatcher), so several calls in one command still offer once.
void notePhaseOutAll(const QList<Server_Card *> &changed)
{
    if (changed.isEmpty()) {
        return;
    }
    Server_CardZone *firstZone = changed.first()->getZone();
    auto *firstPlayer = firstZone ? qobject_cast<Server_Player *>(firstZone->getPlayer()) : nullptr;
    Server_Game *game = firstPlayer ? firstPlayer->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return;
    }
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::PhaseOutAll;
    for (Server_Card *card : changed) {
        // Each card is attributed to the player whose battlefield it is on (an opponent's Aura phased out with a host).
        Server_CardZone *zone = card->getZone();
        auto *player = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : firstPlayer;
        ZoneBatchCard entry;
        entry.card = card;
        entry.leftBattlefield = true; // phased out: a watcher of its own, as it is no longer seen by the board scan
        entry.cardKey = card->getSerial();
        serverrules::applyPublicIdentity(entry, card);
        entry.controllerId = player->getPlayerId();
        entry.ownerId = player->getPlayerId();
        if (library) {
            entry.facts = serverrules::factsOf(*library, card, true);
        }
        event.batch.append(entry);
    }
    game->noteTriggerEvent(event);
}

void out(GameEventStorage &ges,
         Server_Card *card,
         bool indirectly,
         const QSet<Server_Card *> &direct,
         QList<Server_Card *> &changed)
{
    card->setPhasedOut(true, indirectly);
    invalidateStaticIndex(card);
    changed.append(card);
    send(ges, card, true);
    clearArrows(ges, card);
    notePhasing(card, true);
    for (Server_Card *attached : card->getAttachedCards()) {
        if (!attached->getPhasedOut() && !direct.contains(attached)) {
            out(ges, attached, true, direct, changed);
        }
    }
}

void in(GameEventStorage &ges, Server_Card *card, QList<Server_Card *> &changed)
{
    card->setPhasedOut(false);
    invalidateStaticIndex(card);
    changed.append(card);
    send(ges, card, false);
    notePhasing(card, false);
    for (Server_Card *attached : card->getAttachedCards()) {
        if (attached->getPhasedOutIndirectly()) {
            in(ges, attached, changed);
        }
    }
}

/// CR 702.145c/f: a daybound or nightbound permanent that phases in shows the face for the current day or night (the
/// day/night scan skips it while it is phased out, CR 702.26b).
void showDayNightFacesAfterPhaseIn(GameEventStorage &ges, const QList<Server_Card *> &changed)
{
    const Server_CardZone *zone = changed.isEmpty() ? nullptr : changed.first()->getZone();
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (game) {
        game->showDayNightBoundFaces(ges);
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
        notePhaseOutAll(changed);
    }
    return changed;
}

QList<Server_Card *> phaseIn(GameEventStorage &ges, Server_Card *card)
{
    QList<Server_Card *> changed;
    if (card && card->getPhasedOut()) {
        in(ges, card, changed);
        showDayNightFacesAfterPhaseIn(ges, changed);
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
        if (!card->getPhasedOut() || card->getPhasedOutHeld()) {
            continue; // held: "phases out until ...", only the effect that ends it phases it in
        }
        // A `Mode$ CantPhaseIn` static keeps it phased out (with whatever phased out attached to it).
        if (!serverrules::canPhaseIn(card)) {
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
        notice.set_card_name(effecthandlers::nameOf(changed.first()).toStdString());
        notice.set_value(static_cast<int>(changed.size()) - 1);
        ges.enqueueGameEvent(notice, player->getPlayerId());
        if (game) {
            game->showDayNightBoundFaces(ges); // CR 702.145c/f: what phased in shows today's face
        }
    }
    return static_cast<int>(changed.size());
}

QList<Server_Card *> keywordPhasingOut(Server_Game *game, Server_Player *player)
{
    Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    const rules::CardScriptLibrary *library =
        game && game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    QList<Server_Card *> found;
    if (!table || !library) {
        return found;
    }
    // Nothing changes while the keywords are read, so the cards share one view of the board. Without it, every card
    // works through the whole board again, which takes most of a minute on a large one.
    serverrules::BoardEvalScope evalScope(game, *library);
    for (Server_Card *card : table->getCards()) {
        bool unknown = false;
        if (!card->getPhasedOut() && serverrules::canPhaseOut(card) &&
            combatKeywordsOf(*library, card, &unknown).contains(QStringLiteral("Phasing"))) {
            found.append(card);
        }
    }
    return found;
}

int phaseOutKeywordForPlayer(Server_Game *game,
                             Server_Player *player,
                             const QList<Server_Card *> &candidates,
                             GameEventStorage &ges)
{
    const QSet<Server_Card *> direct(candidates.cbegin(), candidates.cend());
    QList<Server_Card *> changed;
    for (Server_Card *card : candidates) {
        if (!card->getPhasedOut()) { // may have phased out already
            out(ges, card, false, direct, changed);
        }
    }
    if (!changed.isEmpty()) {
        notePhaseOutAll(changed);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::PHASED_OUT);
        notice.set_card_name(effecthandlers::nameOf(changed.first()).toStdString());
        notice.set_value(static_cast<int>(changed.size()) - 1);
        ges.enqueueGameEvent(notice, player->getPlayerId());
        Q_UNUSED(game);
    }
    return static_cast<int>(changed.size());
}

} // namespace phasing
