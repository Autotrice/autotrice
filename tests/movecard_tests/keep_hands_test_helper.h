#pragma once

#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "server_response_containers.h"

#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>

/// Keeps every seated player's opening hand through the command gate, finishing the pregame in tests that exercise
/// play after the mulligans.
inline void keepAllOpeningHands(Server_Game *game)
{
    GameEventStorage ges;
    for (Server_AbstractPlayer *player : game->getPlayers()) {
        if (!player || player->getConceded()) {
            continue;
        }
        GameCommand command;
        command.MutableExtension(Command_KeepHand::ext);
        ResponseContainer rc(0);
        player->processGameCommand(command, rc, ges);
    }
    ges.sendToGame(game);
}
