#ifndef SERVER_SHORTCUT_H
#define SERVER_SHORTCUT_H

#include <libcockatrice/protocol/pb/response.pb.h>

class Command_ProposeShortcut;
class Command_StopShortcut;
class GameEventStorage;
class ResponseContainer;
class Server_AbstractParticipant;

/// L1 (docs/forge-rules.md, "Shortcuts"): repeat one command from the proposer's journal a number of times. Each
/// repeat goes through processGameCommand like a command a client sent, so every rule and refusal applies
/// unchanged.
namespace shortcut
{
/// Runs Command_ProposeShortcut for @p who. A refusal changes nothing and logs SHORTCUT_REFUSED. A run ends with
/// SHORTCUT_DONE (iterations done, why it stopped, a before/after summary); the records it made fold into one, so one
/// Command_UndoResolve takes the whole run back.
Response::ResponseCode propose(Server_AbstractParticipant *who,
                               const Command_ProposeShortcut &cmd,
                               ResponseContainer &rc,
                               GameEventStorage &ges);
/// Command_StopShortcut: the running shortcut halts at the end of its current iteration. No effect when none runs.
Response::ResponseCode stop(Server_AbstractParticipant *who, const Command_StopShortcut &cmd, GameEventStorage &ges);
} // namespace shortcut

#endif
