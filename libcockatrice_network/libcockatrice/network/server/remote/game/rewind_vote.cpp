#include "rewind_vote.h"

#include "server_card_effects.h"
#include "server_game.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "undo_entries.h"

#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_rewind_vote.pb.h>

namespace rewindvote
{

namespace
{
void sendResolved(const undoentries::PendingRewind &request,
                  Event_RewindResolved::Outcome outcome,
                  int playerId,
                  int sender,
                  GameEventStorage &ges)
{
    Event_RewindResolved event;
    event.set_request_id(request.id);
    event.set_outcome(outcome);
    event.set_player_id(playerId);
    ges.enqueueGameEvent(event, sender);
}

/// Ends the request without running anything.
void cancel(Server_Game *game, Event_RewindResolved::Outcome outcome, int playerId, GameEventStorage &ges)
{
    const undoentries::PendingRewind request = *game->undoState().rewind;
    game->undoState().rewind.reset();
    sendResolved(request, outcome, playerId, request.requesterId, ges);
}

/// Everyone asked has agreed: runs the rewind through the ordinary undo path.
void execute(Server_Game *game, GameEventStorage &ges)
{
    const undoentries::PendingRewind request = *game->undoState().rewind;
    // The history moved since the request opened (an entry was pushed, undone or evicted): what the players approved is
    // no longer what a rewind would take back.
    if (!game->hasUndoEntries() || game->lastUndoEntry().id != request.newestEntryId) {
        cancel(game, Event_RewindResolved::CANCELLED_BY_ACTION, -1, ges);
        return;
    }
    game->undoState().rewind.reset();
    auto *requester = qobject_cast<Server_Player *>(game->getPlayer(request.requesterId));
    Response::ResponseCode result = Response::RespContextError;
    if (requester) {
        Command_UndoResolve command;
        if (request.targetRecordId >= 0) {
            command.set_to_record_id(request.targetRecordId);
        }
        ResponseContainer rc(0);
        game->undoState().rewindApproved = true;
        result = requester->cmdUndoResolve(command, rc, ges);
        game->undoState().rewindApproved = false;
    }
    sendResolved(request, result == Response::RespOk ? Event_RewindResolved::APPROVED : Event_RewindResolved::REFUSED,
                 -1, request.requesterId, ges);
}
} // namespace

bool isPending(const Server_Game *game)
{
    return const_cast<Server_Game *>(game)->undoState().rewind.has_value();
}

bool approvedRunActive(Server_Game *game)
{
    return game->undoState().rewindApproved;
}

QMap<int, int> otherOwners(Server_Game *game, int requesterId, int firstIndex)
{
    QMap<int, int> owners;
    for (int i = firstIndex; i < game->resolveRecordCount(); ++i) {
        const ResolveRecord &entry = game->resolveRecordAt(i);
        const int owner = entry.casterPlayerId;
        if (undoentries::needsApprovalFrom(entry, requesterId) && game->getPlayers().contains(owner)) {
            ++owners[owner];
        }
    }
    return owners;
}

Response::ResponseCode open(Server_Game *game,
                            int requesterId,
                            int targetRecordId,
                            int firstIndex,
                            const QMap<int, int> &owners,
                            GameEventStorage &ges)
{
    undoentries::State &state = game->undoState();
    if (state.rewind) {
        return Response::RespTooManyRequests; // one pending rewind per game
    }
    undoentries::PendingRewind request;
    request.id = state.nextRewindId++;
    request.requesterId = requesterId;
    request.newestEntryId = game->hasUndoEntries() ? game->lastUndoEntry().id : -1;
    // "The latest entry" is pinned to the entry it is now.
    request.targetRecordId = targetRecordId >= 0 ? targetRecordId : request.newestEntryId;
    targetRecordId = request.targetRecordId;
    request.label = game->resolveRecordAt(firstIndex).displayName(false);
    request.actionCounts = owners;
    request.secondsLeft = TIMEOUT_SECONDS;
    state.rewind = request;

    Event_RewindRequested requested;
    requested.set_request_id(request.id);
    requested.set_requester_player_id(requesterId);
    requested.set_target_record_id(targetRecordId);
    requested.set_target_label(request.label.toStdString());
    for (auto it = owners.cbegin(); it != owners.cend(); ++it) {
        requested.add_approver_player_ids(it.key());
    }
    requested.set_timeout_seconds(TIMEOUT_SECONDS);
    ges.enqueueGameEvent(requested, requesterId);

    for (auto it = owners.cbegin(); it != owners.cend(); ++it) {
        Event_RewindApprovalAsked asked;
        asked.set_request_id(request.id);
        asked.set_requester_player_id(requesterId);
        asked.set_target_record_id(targetRecordId);
        asked.set_target_label(request.label.toStdString());
        asked.set_action_count(static_cast<unsigned int>(it.value()));
        ges.enqueueGameEvent(asked, requesterId, GameEventStorageItem::SendToPrivate, it.key());
    }
    return Response::RespOk;
}

Response::ResponseCode vote(Server_Game *game, int playerId, int voteValue, int requestId, GameEventStorage &ges)
{
    undoentries::State &state = game->undoState();
    if (!state.rewind) {
        return Response::RespContextError;
    }
    undoentries::PendingRewind &request = *state.rewind;
    if (requestId != -1 && requestId != request.id) {
        return Response::RespContextError; // an answer to an earlier request
    }
    if (voteValue == Command_RewindVote::WITHDRAW) {
        if (playerId != request.requesterId) {
            return Response::RespFunctionNotAllowed;
        }
        cancel(game, Event_RewindResolved::WITHDRAWN, playerId, ges);
        return Response::RespOk;
    }
    if (!request.actionCounts.contains(playerId)) {
        return Response::RespFunctionNotAllowed; // only the players asked answer
    }
    if (voteValue == Command_RewindVote::DENY) {
        cancel(game, Event_RewindResolved::DENIED, playerId, ges);
        return Response::RespOk;
    }
    request.approved.insert(playerId);
    if (request.approved.size() >= request.actionCounts.size()) {
        execute(game, ges);
    }
    return Response::RespOk;
}

void cancelOnAction(Server_Game *game, int playerId, GameEventStorage &ges)
{
    if (game->undoState().rewind) {
        cancel(game, Event_RewindResolved::CANCELLED_BY_ACTION, playerId, ges);
    }
}

void tick(Server_Game *game, GameEventStorage &ges)
{
    if (game->undoState().rewind && --game->undoState().rewind->secondsLeft <= 0) {
        cancel(game, Event_RewindResolved::TIMED_OUT, -1, ges);
    }
}

void playerLeft(Server_Game *game, int playerId, GameEventStorage &ges)
{
    undoentries::State &state = game->undoState();
    if (!state.rewind) {
        return;
    }
    undoentries::PendingRewind &request = *state.rewind;
    if (playerId == request.requesterId) {
        cancel(game, Event_RewindResolved::WITHDRAWN, playerId, ges);
        return;
    }
    if (!request.actionCounts.contains(playerId)) {
        return;
    }
    // Leaving is not a vote: the request ends here, so it can neither pass on the remaining approvals nor run while the
    // player is being removed.
    cancel(game, Event_RewindResolved::WITHDRAWN, playerId, ges);
}

} // namespace rewindvote
