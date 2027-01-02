/**
 * @file server_ignore_effect.cpp
 * @brief `IgnoreEffectCost$ N` (CR 116.2): "Any player may pay {N} for that player to ignore this effect until end of
 *        turn." A special action, sent as Command_ActivateAbility with `ignore_effect` on the permanent.
 *
 * The payment is made in full from the pool with CostPayer or nothing changes, and goes on the mana history, so
 * Command_UndoMana refunds it while the payer has not used the ignore. librarySearchRestriction() reads the ignore.
 * Only the library search statics carry it here; other IgnoreEffectCost$ lines are refused by their parsers.
 */

#include "../server.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_cost_info.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_mana.h"
#include "server_player.h"
#include "server_room.h"
#include "server_rules_support.h"

#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

int serverrules::ignoreEffectCostOf(const rules::CardFace &face)
{
    for (const rules::ScriptAbility &line : face.statics) {
        const rules::LibrarySearchStatic spec = rules::LibrarySearchStatic::parse(line);
        if (spec.supported() && spec.ignoreCost > 0) {
            return spec.ignoreCost;
        }
    }
    return 0;
}

Response::ResponseCode Server_Player::payToIgnoreEffect(const Command_ActivateAbility &cmd, GameEventStorage &ges)
{
    Server_Player *controller = this;
    if (cmd.player_id() >= 0 && cmd.player_id() != playerId) {
        controller = qobject_cast<Server_Player *>(game->getPlayer(cmd.player_id()));
    }
    // CR 702.26b: a phased-out permanent's static does not exist, so its effect cannot be paid to ignore.
    Server_Card *card = controller ? serverrules::tableCard(game, controller->getPlayerId(), cmd.card_id()) : nullptr;
    if (!card) {
        return Response::RespNameNotFound;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return Response::RespFunctionNotAllowed;
    }
    const rules::CardFace *face = card->getFaceDown() ? nullptr : serverrules::faceOf(*library, card);
    const int cost = face ? serverrules::ignoreEffectCostOf(*face) : 0;

    const auto refuse = [&](const QString &why) {
        game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), {}, ZoneNames::TABLE, why), playerId, card,
                             ges);
        return Response::RespContextError;
    };
    if (cost <= 0) {
        return refuse(QStringLiteral("this permanent has no effect that can be paid to be ignored"));
    }
    if (game->ignoresEffect(playerId, card)) {
        return refuse(QStringLiteral("you are already ignoring this effect this turn"));
    }

    CostPayRequest request;
    request.hasCost = true;
    request.cost = rules::Cost::parse(QString::number(cost));
    const CostPayResult paid = CostPayer(game, this, library).pay(card, request, manaHistory, &ges);
    if (paid.outcome != CostPayResult::Paid) {
        QStringList why = texts(paid.issues);
        if (!paid.reason.isEmpty()) {
            why.prepend(paid.reason);
        }
        return refuse(why.isEmpty() ? QStringLiteral("the cost was not paid") : why.join(QStringLiteral("; ")));
    }
    game->ignoreEffect(playerId, card);
    ManaRecord record = paid.record;
    record.cardId = card->getId();
    record.cardName = card->getName();
    record.ignoredControllerId = controller->getPlayerId();
    recordManaAction(record);
    return Response::RespOk;
}
