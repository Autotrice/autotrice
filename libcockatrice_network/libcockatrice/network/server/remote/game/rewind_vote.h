#ifndef REWIND_VOTE_H
#define REWIND_VOTE_H

/// UNDO-S4: an undo or rewind-to-point whose range holds other players' entries asks those players first. One
/// request is pending per game (undoentries::State::rewind). All asked players approve: the rewind runs as if the
/// requester had been allowed to. One denies, the requester withdraws, a state-changing command arrives, the timeout
/// passes: it is cancelled and nothing changes. A judge's undo is never asked about.

#include <QMap>
#include <libcockatrice/protocol/pb/response.pb.h>

class Server_Game;
class GameEventStorage;

namespace rewindvote
{

constexpr int TIMEOUT_SECONDS = 60; ///< how long a request waits for answers

/// A request is waiting for answers.
bool isPending(const Server_Game *game);
/// An approved rewind is running: the caster checks of cmdUndoResolve stand aside.
bool approvedRunActive(Server_Game *game);

/// The players other than @p requesterId (and still in the game) who own entries from history index @p firstIndex
/// to the newest, with how many each owns. Empty: the rewind is the requester's own and runs at once.
QMap<int, int> otherOwners(Server_Game *game, int requesterId, int firstIndex);

/// Opens a request for the rewind that starts at history index @p firstIndex. RespTooManyRequests when one is
/// already pending.
Response::ResponseCode open(Server_Game *game,
                            int requesterId,
                            int targetRecordId,
                            int firstIndex,
                            const QMap<int, int> &owners,
                            GameEventStorage &ges);

/// An answer from @p playerId. @p vote is Command_RewindVote::Vote. @p requestId is the request the answer is for,
/// refused when another one is pending by now; -1 (a client that does not say) answers the pending one.
Response::ResponseCode vote(Server_Game *game, int playerId, int vote, int requestId, GameEventStorage &ges);

/// A player sent a state-changing command (or an own-only undo): the pending request is cancelled.
void cancelOnAction(Server_Game *game, int playerId, GameEventStorage &ges);

/// Once a second from the game's ping clock: cancels the request when its time is up.
void tick(Server_Game *game, GameEventStorage &ges);

/// A player left the game: the requester leaving withdraws the request; an asked player leaving is dropped, and
/// the rewind runs when nobody is left to ask.
void playerLeft(Server_Game *game, int playerId, GameEventStorage &ges);

} // namespace rewindvote

#endif
