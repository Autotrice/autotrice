/**
 * @file server_morph.cpp
 * @brief KW-MORPH: turning a face-down Morph or Disguise permanent face up for its cost (CR 702.37e, 702.168d).
 *
 * A special action: no stack, any time the player has priority. Command_FlipCard with `pay_cost` pays the card's
 * turn-face-up cost from the pool with CostPayer (the payment goes on the mana history, so Command_UndoMana refunds it
 * and turns the permanent face down again), then runs the ordinary flip, which fires TurnFaceUp triggers. Casting the
 * card face down for {3} is priced by CostPayer itself (a face-down spell of a card with Morph or Disguise).
 *
 * KW-CLOAK (CR 701.58): a face-down card put there by Cloak has no morph cost, but its controller may turn it face up
 * for its mana cost if it is a creature card. The same Command_FlipCard pay_cost path prices that cost.
 */

#include "../server.h"
#include "effect_support_counter_mill.h"
#include "effect_support_untap_face_up.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_room.h"
#include "server_rules_support.h"

#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

Response::ResponseCode
Server_Player::cmdFlipCard(const Command_FlipCard &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!cmd.pay_cost()) {
        return Server_AbstractPlayer::cmdFlipCard(cmd, rc, ges);
    }
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed; // automation off: nothing is paid; flip it by hand
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *table = zones.value(ZoneNames::TABLE);
    if (cmd.zone() != ZoneNames::TABLE || cmd.face_down() || !library || !table) {
        return Response::RespFunctionNotAllowed;
    }
    Server_Card *card = table->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }
    if (!card->getFaceDown()) {
        return Response::RespContextError;
    }

    Event_GameLogNotice event;
    event.set_card_id(card->getId());
    event.set_zone_name(ZoneNames::TABLE);
    // A `Event$ TurnFaceUp` replacement may keep it face down (Karlov Watchdog, Unable to Scream) or give it
    // counters: both are judged before the cost is paid, so a refusal changes nothing.
    const QString turnUpRefusal = effectsupport::turnFaceUpRefusal(game, *library, card, this);
    if (!turnUpRefusal.isEmpty()) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:turn-face-up"), card->getName(), QStringLiteral("morph"),
                               {}, turnUpRefusal, QStringLiteral("activate"));
        game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), {}, ZoneNames::TABLE, turnUpRefusal), playerId,
                             card, ges);
        return Response::RespContextError;
    }
    // The card is still hidden: notices don't name it until the flip succeeds.
    QString refusal;
    bool unsupported = false;
    rules::AltCastSpec spec;
    // KW-CLOAK (CR 701.58): a cloaked card is turned face up for its mana cost, if it is a creature card.
    rules::Cost cloakCost;
    bool cloakTurnUp = false;
    const rules::CardFace *face = serverrules::printedFaceOf(*library, card);
    if (!face) {
        refusal = QStringLiteral("no card script for this card: turn it face up by hand");
    } else {
        spec = rules::AltCastSpec::firstSupported(*face, rules::AltCastSpec::Morph);
        if (spec.kind == rules::AltCastSpec::None) {
            spec = rules::AltCastSpec::firstSupported(*face, rules::AltCastSpec::Disguise);
        }
        if (spec.kind == rules::AltCastSpec::None) {
            if (card->isCloaked()) {
                if (face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Creature"))) {
                    cloakTurnUp = true;
                    cloakCost = rules::Cost::parse(face->manaCost);
                } else {
                    refusal = QStringLiteral("a cloaked non-creature card can't be turned face up");
                }
            } else {
                for (const QString &line : face->keywords) {
                    const rules::AltCastSpec::Kind kind = rules::AltCastSpec::parse(line).kind;
                    unsupported |= kind == rules::AltCastSpec::Morph || kind == rules::AltCastSpec::Disguise;
                }
                refusal = unsupported ? QStringLiteral("this turn-face-up cost is paid by hand")
                                      : QStringLiteral("this card has no morph or disguise cost");
            }
        }
    }
    if (!refusal.isEmpty()) {
        if (unsupported) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:turn-face-up"), card->getName(),
                                   QStringLiteral("morph"), {}, refusal, QStringLiteral("activate"));
        }
        game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), {}, ZoneNames::TABLE, refusal), playerId, card,
                             ges);
        return unsupported ? Response::RespFunctionNotAllowed : Response::RespContextError;
    }

    CostPayRequest request;
    request.hasCost = true;
    request.purposeKind = rules::SpendPurpose::TurnFaceUp; // a special action (CR 116.2b)
    request.turnUpKeyword = QStringLiteral("Disguise");
    if (cloakTurnUp) {
        request.turnUpKeyword = QStringLiteral("Cloak");
    } else if (spec.kind == rules::AltCastSpec::Morph) {
        request.turnUpKeyword = QStringLiteral("Morph");
    }
    request.cost = cloakTurnUp ? cloakCost : spec.cost;
    CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
    // The price is not the one on the card when a static changed it: say which ones did.
    QStringList changedBy;
    for (const CostAdjustment &adjustment : std::as_const(paid.adjustments)) {
        changedBy << adjustment.cardName;
    }
    changedBy.removeDuplicates();
    const QString changed = changedBy.isEmpty()
                                ? QString()
                                : QStringLiteral("the cost is changed by %1").arg(changedBy.join(QStringLiteral(", ")));
    if (paid.outcome != CostPayResult::Paid) {
        QStringList why = paid.issues;
        if (!paid.reason.isEmpty()) {
            why.prepend(paid.reason);
        }
        if (why.isEmpty()) {
            why << QStringLiteral("the turn-face-up cost was not paid");
        }
        if (!changed.isEmpty()) {
            why << changed;
        }
        game->enqueueRefusal(
            gaplog::resolveRefusedNotice(card->getId(), {}, ZoneNames::TABLE, why.join(QStringLiteral("; "))), playerId,
            card, ges);
        return Response::RespContextError;
    }
    ManaRecord record = paid.record;
    record.cardId = card->getId();
    record.cardName = card->getName();
    record.turnedUpRecorded = true;
    record.faceDownByBefore = card->getFaceDownBy();
    recordManaAction(record);
    const Response::ResponseCode flipped = Server_AbstractPlayer::cmdFlipCard(cmd, rc, ges);
    QList<std::pair<QString, int>> megamorphCounters;
    if (spec.megamorph && flipped == Response::RespOk && !card->getFaceDown()) {
        // CR 702.37b, 614.1e: a permanent turned face up for its megamorph cost gets a +1/+1 counter from its own
        // replacement effect, or what the board's counter lines make of it.
        const QString plusOne = QStringLiteral("+1/+1");
        const int landing =
            effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), card, this, plusOne, 1, this);
        megamorphCounters = effectsupport::applyTurnFaceUpCounters(ges, this, table, card, {{plusOne, landing}});
    }
    if (flipped == Response::RespOk && !manaHistory.isEmpty() && manaHistory.last().turnedUpRecorded &&
        manaHistory.last().cardId == card->getId()) {
        // The counters it got as it turned up are part of this payment's undo: turning it down takes them off.
        manaHistory.last().turnUpCounters = getLastFlipCounters() + megamorphCounters;
    }
    if (!changed.isEmpty() && flipped == Response::RespOk) {
        QString spent = paid.spend.spend.toString();
        if (paid.spend.life > 0) {
            spent += QStringLiteral(", %1 life").arg(paid.spend.life);
        }
        event.set_notice_type(Event_GameLogNotice::COST_PAID);
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString()); // face up now
        event.set_value(paid.spend.spend.total());
        event.set_reason(QStringLiteral("%1; %2").arg(spent, changed).toStdString());
        ges.enqueueGameEvent(event, playerId);
    }
    return flipped;
}
