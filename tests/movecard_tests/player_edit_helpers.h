/** @file player_edit_helpers.h
 *  @brief Changes a player makes by hand, sent the way a client sends them.
 *  @ingroup Tests
 */

#ifndef PLAYER_EDIT_HELPERS_H
#define PLAYER_EDIT_HELPERS_H

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_response_containers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>

/// The controller of @p card types @p pt on it. Unlike Server_Card::setPT, the server knows this as the player's edit
/// and keeps it when it works out P/T again (a face-up card on the battlefield, automation on). Typing the card's own
/// base P/T clears an earlier edit.
inline void typePt(Server_Card *card, const QString &pt)
{
    auto *player = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    ASSERT_NE(player, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(card->getZone()->getName().toStdString());
    cmd->set_card_id(card->getId());
    cmd->set_attribute(AttrPT);
    cmd->set_attr_value(pt.toStdString());
    ResponseContainer rc(0);
    GameEventStorage ges;
    player->getGame()->recomputeStatics(ges); // the P/T the player sees and edits is the server's own
    ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(player->getGame());
    ASSERT_EQ(card->getPT(), pt);
}

#endif // PLAYER_EDIT_HELPERS_H
