#pragma once

#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"

#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>

class FakeServer : public Server
{
public:
    FakeServer()
    {
        setDatabaseInterface(new Servatrice_InMemoryDatabaseInterface());
    }
};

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

/// The position of the option keyed @p key in @p game's open prompt, or -1. The server may order a list (creature
/// types: the player's own first), so tests answer by key rather than by a fixed position.
template <typename Game> inline int pendingOptionIndex(const Game *game, const QString &key)
{
    const auto *pending = game ? game->getPendingResolve() : nullptr;
    if (!pending) {
        return -1;
    }
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].key == key) {
            return i;
        }
    }
    return -1;
}
