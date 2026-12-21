#ifndef UNDO_ENTRIES_H
#define UNDO_ENTRIES_H

/// UNDO-S3: every state-changing command (and the server's own untap and turn draw) of an automated game becomes one
/// undoable Snapshot entry in the resolve history, unless it pushed a record of its own.
///
/// A Scope captures the game before the work and, when it finishes, diffs that against the state after (game_state_
/// snapshot.h): the difference, as the values to put back, is the entry's reverse delta. Nothing is hooked, so no
/// writer can be missed. Keyframes (a whole snapshot at game start and at each turn start) let a rewind of a whole
/// run of Snapshot entries restore the nearest keyframe in one step.

#include "game_state_snapshot.h"

#include <QList>
#include <QString>
#include <memory>

class Server_Game;
class GameCommand;
struct ResolveRecord;

namespace undoentries
{

constexpr int MAX_KEYFRAMES = 12; ///< the game-start keyframe and the newest turn starts

struct Keyframe
{
    int turn = 0;
    int nextEntryId = 0; ///< the id the first entry after this keyframe gets
    std::shared_ptr<const gamestate::GameStateSnapshot> snapshot;
};

struct State
{
    int scopeDepth = 0; ///< a Scope inside another one does nothing: the outer one covers it
    QList<Keyframe> keyframes;
};

/// Captures on construction and pushes the entry on finish(), when nothing was recorded meanwhile and the state
/// differs. Inactive (free) when automation is off, the game has not started, or another Scope is open.
class Scope
{
public:
    Scope(Server_Game *game, int actorId, const QString &label, bool labelHidden = false);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

    [[nodiscard]] bool active() const
    {
        return before != nullptr;
    }
    /// Ends the scope. @p keep false discards it (the command failed, or paused on a prompt, or made its own record).
    void finish(bool keep = true);

private:
    Server_Game *game;
    int actorId;
    QString label;
    bool labelHidden = false;
    std::shared_ptr<gamestate::GameStateSnapshot> before;
    int resolvesBefore = 0;
};

/// "Play Forest", "Create token: Goblin", "Tap Sol Ring", ... read before the command runs.
/// @p hidden (when given) is set when the label names a card read from a hidden zone (hand, library): the entry is then
/// pushed with a hidden name, shown only to its actor and a judge.
QString labelForCommand(Server_Game *game, int playerId, const GameCommand &command, bool *hidden = nullptr);

/// A keyframe of the game as it is now (game start, turn start).
void captureKeyframe(Server_Game *game);
void clearKeyframes(Server_Game *game);
/// Puts the game back to the keyframe taken right before entry @p entryId was pushed; false when there is none.
bool restoreKeyframeBefore(Server_Game *game, int entryId);

/// Applies a Snapshot entry's reverse delta. Empty on success, else why it was refused.
QString undoEntry(Server_Game *game, const ResolveRecord &entry);

} // namespace undoentries

#endif
