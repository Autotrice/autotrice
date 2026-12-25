#include "server_top_card_statics.h"

#include "../server.h"
#include "../server_room.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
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
    bool hand = false; ///< a shared MayLookAt$ Player static shows this player's hand
};

/// Where a static's host may sit for it to apply, as the zone name the server keeps (`EffectZone$` may name a list).
bool hostMayApply(const rules::ScriptAbility &ability, const QString &zoneName)
{
    const QString zones = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    for (const QString &raw : zones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (zone == QLatin1String("All")) {
            return true;
        }
        if ((zone == QLatin1String("Battlefield") && zoneName == ZoneNames::TABLE) ||
            (zone == QLatin1String("Command") && zoneName == ZoneNames::COMMAND) ||
            (zone == QLatin1String("Exile") && zoneName == ZoneNames::EXILE)) {
            return true;
        }
    }
    return false;
}

/// The players a look shows the cards to: the controller for a private look, everyone for a reveal.
QList<Server_Player *>
lookersOf(const rules::LookTopStatic &spec, Server_Player *controller, const QList<Server_Player *> &players)
{
    if (spec.show == rules::LookTopStatic::Show::Reveal) {
        return players;
    }
    return {controller};
}

/// Shows matching face-down permanents to the lookers (`MayLookAt$ ... | AffectedZone$ Battlefield`). @p effect is
/// the Effect hosting the line, when one does: its remembered set is what `IsRemembered` reads.
void markFaceDownPermanents(const rules::CardScriptLibrary &library,
                            const rules::LookTopStatic &spec,
                            Server_Player *controller,
                            const Server_Card *host,
                            const QList<Server_Player *> &players,
                            const EffectStaticSource *effect = nullptr)
{
    const QList<Server_Player *> lookers = lookersOf(spec, controller, players);
    for (Server_Player *owner : players) {
        for (Server_Card *card : permanentsOf(owner)) {
            if (!card->getFaceDown()) {
                continue;
            }
            rules::CardFacts facts = factsOf(library, card, owner == controller, card == host, false, host);
            facts.ownerKnown = true;
            facts.youOwn = owner == controller;
            if (effect) {
                markRemembered(facts, *effect, card);
            }
            if (spec.battlefieldSelector.matches(facts) != rules::Match::Yes) {
                continue;
            }
            for (Server_Player *looker : lookers) {
                card->addMayLookFaceDown(looker->getPlayerId());
            }
        }
    }
}

/// The cards recorded as exiled with @p host (EXILED-WITH EffectStatic entries), for `Card.ExiledWithSource`.
/// Nothing is recorded: the set is empty, and no hidden card is taken for the host's.

/// Shows the hidden exiled cards a selector names to the lookers (`AffectedZone$ Exile`). The permission is kept on
/// the card and cleared when it changes zone, as a play grant's look is.
void markExiledCards(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const rules::LookTopStatic &spec,
                     Server_Player *controller,
                     const Server_Card *host,
                     const QList<Server_Player *> &players,
                     const EffectStaticSource *effect = nullptr)
{
    const QList<Server_Player *> lookers = lookersOf(spec, controller, players);
    // ExiledWithSource is judged from the host's own exile records, never assumed: card.ExiledWithSource must not
    // show an opponent's foretold or hideaway card (exile is a public zone once a card is face up).
    const QSet<const Server_Card *> recorded = serverrules::exiledWithHost(game, host);
    for (Server_Player *owner : players) {
        const Server_CardZone *exile = owner->getZones().value(ZoneNames::EXILE, nullptr);
        for (Server_Card *card : exile ? exile->getCards() : QList<Server_Card *>()) {
            if (!card->getFaceDown()) {
                continue; // a face-up card in exile is already shown
            }
            rules::CardFacts facts = factsOf(library, card, owner == controller, card == host, false, host);
            facts.ownerKnown = true; // in exile "YouCtrl" and "YouOwn" both mean the owner
            facts.youOwn = owner == controller;
            facts.offBattlefield = true;
            facts.exiledWithSourceKnown = true;
            facts.exiledWithSource = recorded.contains(card);
            if (effect) {
                markRemembered(facts, *effect, card);
            }
            if (spec.exileSelector.matches(facts) != rules::Match::Yes) {
                continue;
            }
            for (Server_Player *looker : lookers) {
                card->addMayLookFaceDown(looker->getPlayerId());
            }
        }
    }
}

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

/// Shows the hand cards a shared MayLookAt$ static covers to everyone, once each (the cards already shown are kept in
/// the zone). A card that left the hand is forgotten, so it is shown again if it comes back; with no static the set
/// empties and nothing is sent.
void showHand(Server_CardZone *hand, int ownerId, bool wanted, GameEventStorage &ges)
{
    QSet<int> &shown = hand->staticRevealedCardIds();
    if (!wanted) {
        shown.clear();
        return;
    }
    QSet<int> present;
    Event_RevealCards reveal;
    for (Server_Card *card : hand->getCards()) {
        present.insert(card->getId());
        if (shown.contains(card->getId())) {
            continue;
        }
        reveal.add_card_id(card->getId());
        card->getInfo(reveal.add_cards());
    }
    shown = present;
    if (reveal.card_id_size() == 0) {
        return;
    }
    reveal.set_zone_name(hand->getName().toStdString());
    ges.enqueueGameEvent(reveal, ownerId);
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
        // One look line, from a permanent or from an Effect: its gate then what it shows.
        auto applyLook = [&](const rules::LookTopStatic &spec, Server_Player *controller, const Server_Card *host,
                             const rules::CardFace *face, const EffectStaticSource *effect) {
            // IsPresent$ / CheckSVar$ on the host: the same gate a Continuous static carries, judged here.
            if (spec.condition.conditional) {
                const std::shared_ptr<const rules::BoardView> board =
                    buildBoardShared(players, *library, controller, host, anyTypeChangingStatic(players, *library),
                                     conditionReadsKeywords(spec.condition, face->svars));
                if (spec.condition.evaluate(spec.condition.measure(*board, face->svars)) != rules::Match::Yes) {
                    return;
                }
            }
            if (spec.coversZone(QStringLiteral("Library"))) {
                for (Server_Player *owner : players) {
                    if (!spec.allLibraries && owner != controller) {
                        continue;
                    }
                    Wanted &w = wanted[owner->getPlayerId()];
                    (spec.show == rules::LookTopStatic::Show::Reveal ? w.reveal : w.look) = true;
                }
            }
            if (spec.coversZone(QStringLiteral("Hand")) && spec.handScope != rules::LookTopStatic::HandScope::None) {
                for (Server_Player *owner : players) {
                    const bool own = owner == controller;
                    const bool covered = spec.handScope == rules::LookTopStatic::HandScope::All ||
                                         (spec.handScope == rules::LookTopStatic::HandScope::Own ? own : !own);
                    if (covered) {
                        wanted[owner->getPlayerId()].hand = true;
                    }
                }
            }
            if (spec.coversZone(QStringLiteral("Battlefield"))) {
                markFaceDownPermanents(*library, spec, controller, host, players, effect);
            }
            if (spec.coversZone(QStringLiteral("Exile"))) {
                markExiledCards(game, *library, spec, controller, host, players, effect);
            }
        };
        auto scanHost = [&](Server_Player *controller, const Server_Card *host, const rules::CardFace *printed) {
            if (!printed || printed->statics.isEmpty()) {
                return;
            }
            const Server_CardZone *hostZone = host->getZone();
            if (!hostZone) {
                return;
            }
            const rules::CardFace *face = faceOf(*library, host);
            if (!face) {
                return;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                const rules::LookTopStatic spec = rules::LookTopStatic::parse(ability);
                if (!spec.isSupported() || !hostMayApply(ability, hostZone->getName())) {
                    continue;
                }
                applyLook(spec, controller, host, face, nullptr);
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
        // EffectZone$ Command: a vanguard, plane or emblem static works from its owner's command zone.
        for (Server_Player *controller : players) {
            const Server_CardZone *command = controller->getZones().value(ZoneNames::COMMAND, nullptr);
            for (Server_Card *host : command ? command->getCards() : QList<Server_Card *>()) {
                if (host->getFaceDown() || host->isOfferedTrigger()) {
                    continue;
                }
                scanHost(controller, host, printedFaceOf(*library, host));
            }
        }
        // Effect-hosted looks (Gustha's Scepter, Lumbering Laundry): a resolved Effect is active wherever its
        // source card is, so its line's EffectZone$ default (Battlefield, for a permanent's static) says nothing.
        for (const EffectStaticSource &effect : effectStaticSources(game, *library)) {
            const rules::LookTopStatic spec = rules::LookTopStatic::parse(effect.ability);
            if (!spec.isSupported() || !effect.face) {
                continue;
            }
            applyLook(spec, effect.controller, effect.card, effect.face, &effect);
        }
    }

    // Every player, conceded ones too, so a flag a static set is cleared once it stops applying.
    bool anyTopCardChanged = false;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *owner = qobject_cast<Server_Player *>(each);
        if (!owner) {
            continue;
        }
        const Wanted w = wanted.value(owner->getPlayerId());
        if (Server_CardZone *hand = owner->getZones().value(ZoneNames::HAND, nullptr)) {
            showHand(hand, owner->getPlayerId(), w.hand, ges);
        }
        Server_CardZone *deck = owner->getZones().value(ZoneNames::DECK, nullptr);
        if (!deck) {
            continue;
        }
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
