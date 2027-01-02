#pragma once

#include "keep_hands_test_helper.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_response_containers.h"

#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>

class FakeServer : public Server
{
public:
    FakeServer()
    {
        setDatabaseInterface(new Servatrice_InMemoryDatabaseInterface());
    }
};

/// #3313: a player can't pass a step or the turn while a trigger waits, but a judge can. A test about what a step or a
/// turn offers, not about passing, sends its passes as a judge's, so it may leave a trigger waiting and go on.
inline void passAsJudge(const GameCommand &command, GameEventStorage &ges)
{
    if (command.HasExtension(Command_NextTurn::ext) || command.HasExtension(Command_SetActivePhase::ext)) {
        ges.setForcedByJudge(0);
    }
}

/// #4680: a seat resolves the top of the stack. A test about what a resolution does, not about the order, calls this to
/// resolve a buried card: @p ges is then forced by a judge. A test of the order refusal must not call it.
template <typename Player> inline void asJudgeIfBuried(Player *player, int cardId, GameEventStorage &ges)
{
    const auto &order = player->getGame()->stack().getStackOrder(); // bottom to top
    for (int i = 0; i + 1 < order.size(); ++i) {
        if (order[i].playerId == player->getPlayerId() && order[i].cardId == cardId) {
            ges.setForcedByJudge(player->getPlayerId());
        }
    }
}

template <typename Player>
inline void asJudgeIfBuried(Player *player, const GameCommand &command, GameEventStorage &ges)
{
    if (command.HasExtension(Command_ResolveCard::ext)) {
        asJudgeIfBuried(player, command.GetExtension(Command_ResolveCard::ext).card_id(), ges);
    }
}

/// Whether @p ges holds a game log notice of @p type.
inline bool announced(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            return true;
        }
    }
    return false;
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
