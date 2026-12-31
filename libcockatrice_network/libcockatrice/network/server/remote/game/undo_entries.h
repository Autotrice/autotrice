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
#include <QMap>
#include <QSet>
#include <QString>
#include <memory>
#include <optional>

class Server_Game;
class GameCommand;
class GameEventStorage;
struct KeptUndoHistory;
struct PendingResolve;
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

/// The one card an entry is about (empty: several cards, a face-down card, or none).
struct CardIdentity
{
    QString name;
    QString providerId;
};

/// How a Scope decides what to record.
enum class ScopeKind
{
    Command, ///< a player's command: its first segment is an entry even when only the phase moved
    Pacing   ///< the server's own turn structure: an entry only when something moved, changed or was created
};

/// UNDO-S4: the one rewind request of a game that waits for the other players it would undo (rewind_vote.h).
struct PendingRewind
{
    int id = 0;
    int requesterId = -1;
    int targetRecordId = -1; ///< Command_UndoResolve.to_record_id; -1: undo the latest entry
    int newestEntryId = -1;  ///< the newest history entry when the request opened: if it changed, nothing is rewound
    QString label;
    QMap<int, int> actionCounts; ///< asked player -> how many of their entries the rewind would undo
    QSet<int> approved;
    int secondsLeft = 0; ///< counted down once a second by the game's ping clock
};

struct State
{
    int scopeDepth = 0; ///< a Scope inside another one is a child: it splits the outer one's work into entries
    QList<Keyframe> keyframes;
    bool autoAdvanceHeld = false; ///< a rewind just happened: no server step advance until a player acts
    int nextGroupId = 1;          ///< the next id for a group of triggers one event fired together
    // The open chain of segments (the outermost Scope and the children inside it).
    std::shared_ptr<gamestate::GameStateSnapshot> cursor;     ///< the state after the last segment closed
    std::shared_ptr<gamestate::GameStateSnapshot> lastBefore; ///< the state before the newest entry this chain made
    int lastId = -1;                                          ///< that entry's id (-1: none yet)
    int chainResolves = 0;                                    ///< resolves recorded when the chain began
    int outerActor = -1;
    QString outerLabel;
    bool outerHidden = false; ///< the outer label names a card from a hidden zone
    CardIdentity outerCard;
    ScopeKind outerKind = ScopeKind::Command;
    bool commandFlushed = false; ///< the command's own work before the server's steps already has its entry
    bool stepEntry = false;      ///< an entry was pushed since the last step boundary: the step's hop joins it
    /// The open command added its work to an earlier resolve record (an enter prompt's answer): no Snapshot entry.
    bool joinedRecord = false;
    int joinedRecordId = -1;      ///< the record that command joined, if known
    bool promptAnswerCmd = false; ///< the open command answers a prompt (or continues its resolve)
    /// Capture kept on records with hand-written steps: the command's before state and the baseline for the next
    /// record pushed in it, its last record for the final extension of that record's delta, the state after the
    /// last sealed record (where the command's tail starts) for the primary record, and the before state of an open
    /// prompt carried across commands.
    std::shared_ptr<const gamestate::GameStateSnapshot> commandBefore;
    std::shared_ptr<const gamestate::GameStateSnapshot> recordBefore;
    std::shared_ptr<const gamestate::GameStateSnapshot> promptBefore;
    std::shared_ptr<const gamestate::GameStateSnapshot> lastRecordBefore;
    int lastRecordId = -1;
    /// The last record already carried a delta prefix when pushed (a paused resolve's earlier segments).
    bool lastRecordCarriesPrefix = false;
    int primaryRecordId = -1;
    std::shared_ptr<const gamestate::GameStateSnapshot> tailBefore;
    QSet<const gamestate::GameStateSnapshot *> temporaryBaselines;
    bool forgetting = false; ///< forgetHistory ran in the open command: the command makes no entry
    bool keepsEntry = false; ///< see keepEntry, as the two below
    int payerId = -1;
    int payerSerial = -1;
    std::optional<PendingRewind> rewind; ///< UNDO-S4: at most one per game
    int nextRewindId = 1;
    bool rewindApproved = false; ///< true only while an approved rewind runs: it skips the caster and vote checks
};

/// Captures on construction and pushes the entry on finish(), when nothing was recorded meanwhile and the state
/// differs. Inactive (free) when automation is off, the game has not started, or another Scope is open.
class Scope
{
public:
    Scope(Server_Game *game,
          int actorId,
          const QString &label,
          ScopeKind kind = ScopeKind::Command,
          bool labelHidden = false,
          const CardIdentity &card = CardIdentity());
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

    [[nodiscard]] bool active() const
    {
        return before != nullptr;
    }
    /// Ends the scope. @p keep false discards it (the command failed, or paused on a prompt, or made its own record).
    /// @p onlyIfMoved: the work ended by opening a question whose record starts after it. It is an entry when it moved
    /// or changed something, but opening the question alone is none.
    void finish(bool keep = true, bool onlyIfMoved = false);

private:
    Server_Game *game;
    int actorId;
    QString label;
    ScopeKind kind;
    bool labelHidden = false;
    CardIdentity card;
    std::shared_ptr<gamestate::GameStateSnapshot> before; ///< the outermost scope only
    bool child = false;                                   ///< inside another scope: it closes a segment of its own
    bool open = false;
    int resolvesBefore = 0;
};

/// The server just left a step (@p label names it, "T5 · Upkeep (Alice)"): the move is a step entry, a rewind point
/// at the start of that step (system actor, not counted toward the history cap). When the step already made an entry
/// of its own (the untap, the turn draw) the move joins that one instead, so undoing it returns to the step's start.
void closeStep(Server_Game *game, const QString &label);

/// A step entry's actor: the server, not a player.
constexpr int SYSTEM_ACTOR = -1;

/// True while a capture Scope is open (a command or a pacing action is running): work that pushes no record of its
/// own is taken back by that scope's Snapshot delta.
[[nodiscard]] bool scopeActive(Server_Game *game);

/// True when undoing @p entry needs @p playerId's approval: another player's action. The server's own step entries
/// (system actor) never do, nor do the player's own.
[[nodiscard]] bool needsApprovalFrom(const ResolveRecord &entry, int playerId);

/// Closes the open chain's current segment now, as an entry of the outer scope's label. For code that is about to
/// record a resolve of its own, so the work before it keeps its entry. No-op outside a scope or after a resolve.
void closeSegment(Server_Game *game);

/// True while a prompt is open whose answer makes the record that undo takes back, so the command that opened it makes
/// no entry. A card's own enter question is not one (#2569): the card was played by the command itself.
bool promptMakesRecord(const Server_Game *game);
/// True while the open prompt belongs to a resolve that already ran part of its effect and waits for an answer.
bool promptPaused(const Server_Game *game);

/// A group of triggers one event fired together: a fresh group id (> 0) for the caller to put on every record.
int newGroupId(Server_Game *game);

/// The open command's work was added to an earlier resolve record (Server_Game::addToResolve), so undoing that record
/// takes it back: the command records no Snapshot entry of its own. No-op outside a command.
void noteJoinedRecord(Server_Game *game, int recordId = -1);
/// Marks the open command as answering a prompt, so a record pushed from it starts at the prompt's before-capture.
void notePromptAnswerCommand(Server_Game *game);

/// The before-capture of the command open now, for a prompt it opens to carry across commands (null outside a
/// command).
std::shared_ptr<const gamestate::GameStateSnapshot> currentCommandBefore(Server_Game *game);
/// The before-capture for a record about to be made: the open command's (or prompt's), else a fresh capture held
/// until the record's delta is attached (for tests and server paths that make a record outside a command Scope).
std::shared_ptr<const gamestate::GameStateSnapshot> recordBeforeForCapture(Server_Game *game);
/// Drops a before-capture taken by recordBeforeForCapture when the operation refused before pushing a record.
void discardRecordBefore(Server_Game *game, const std::shared_ptr<const gamestate::GameStateSnapshot> &before);
/// A prompt was opened: takes @p snapshot as its before-capture if it has none, holding its cards alive.
void notePromptOpened(Server_Game *game, PendingResolve &pending);
/// The open prompt closed: the before-capture it carried is kept until the command using it finishes.
void notePromptClosed(Server_Game *game, const PendingResolve &pending);
/// Releases the held before-capture of prompt @p pending (prompt closed without a record), no-op when it is still
/// carried by another prompt or the open command.
void releasePromptBefore(Server_Game *game, const PendingResolve &pending);

/// Called by Server_Game::pushResolveRecord before the record is appended: attaches its reverse delta from the
/// command's kept before-capture (the previous baseline for a second record of the same command) and advances the
/// baseline. A record that already carries a before-capture (a paused resolve) uses that.
void noteRecordPushed(Server_Game *game, ResolveRecord &record);
/// Called when the outer Scope finishes: extends the delta of the command's unsealed last record to the final state,
/// adds the command's sealed tail to its primary record, merges a joined command's changes into the record it joined,
/// and releases the captures held for the command.
void finishRecordCapture(Server_Game *game);
/// Finalizes the delta of the record pushed last in the open command at the current state before the server's
/// automatic step advance. The step advance (and anything else after the record) is the command's tail: it is added
/// to the primary record at finish, so undoing another record of the command leaves the advance alone while undoing
/// the primary record takes the whole command, phase change included, back. No-op outside a command or without an
/// unsealed record.
void sealRecordCapture(Server_Game *game);
/// Puts back what @p record's delta changed and its hand-written steps did not; empty on success, else the reason.
/// @p beforeSteps is the game right before the steps ran (see GameStateDelta::reconcile).
QString reconcileRecord(Server_Game *game,
                        const ResolveRecord &record,
                        const gamestate::GameStateSnapshot *beforeSteps = nullptr,
                        bool *changed = nullptr);

/// A command that records a mana action makes no entry, as Undo mana takes it back. This one it can't take back (a paid
/// cycling), so it makes an entry all the same: without one, nothing below it could be undone any more.
/// Its undo puts the old mana back, so mana made after payment number @p serial of @p payerId has to be undone first.
void keepEntry(Server_Game *game, int payerId, int serial);
[[nodiscard]] bool keepsEntry(Server_Game *game);

/// True when the open command pushed a resolve record of its own (not an earlier command's record).
bool commandMadeResolve(Server_Game *game);

/// "Play Forest", "Create token: Goblin", "Tap Sol Ring", ... read before the command runs.
/// @p hidden (when given) is set when the label names a card read from a hidden zone (hand, library): the entry is then
/// pushed with a hidden name, shown only to its actor and a judge.
/// @p card (when given) gets the card's identity when the command is about exactly one face-up card.
QString labelForCommand(Server_Game *game,
                        int playerId,
                        const GameCommand &command,
                        bool *hidden = nullptr,
                        CardIdentity *card = nullptr);

/// A rewind finished: the server's own step advance (the turn draw, the untap-upkeep-draw pacing) stays off until a
/// player acts, so it cannot redo what was just undone.
void noteRewind(Server_Game *game);
/// True while the hold from noteRewind stands.
bool autoAdvanceHeld(Server_Game *game);
/// A player acted: the server's step advance may run again.
void releaseAutoAdvanceHold(Server_Game *game);

/// A player's zones went away or were made anew (a concession, its withdrawal, a player who leaves): entries and
/// keyframes from before name cards and players that are gone, so none of them can be undone any more. The open command
/// makes no entry either.
void forgetHistory(Server_Game *game);

/// A keyframe of the game as it is now (game start, turn start).
void captureKeyframe(Server_Game *game);
void clearKeyframes(Server_Game *game);
/// Puts the game back to the keyframe taken right before entry @p entryId was pushed; false when there is none.
bool restoreKeyframeBefore(Server_Game *game, int entryId);

/// #3713: a paid activation makes no entry, so the undo of an older one would take its ability off the stack and leave
/// the payment. Why the entries from history index @p firstIndex on can't be undone by @p playerId while Undo mana can
/// still take such a payment back; empty when nothing is in the way.
QString paidAbilityInTheWay(Server_Game *game, int firstIndex, int playerId);

/// The whole game as it is now, to put back when something that has begun is refused after all, with the undo history.
class KeptGame
{
public:
    explicit KeptGame(Server_Game *_game);
    ~KeptGame();
    KeptGame(const KeptGame &) = delete;
    KeptGame &operator=(const KeptGame &) = delete;
    /// Can be called again. False, changing nothing, when it can't be put back; the players get the table again then.
    bool putBack();
    /// The state the game was in when this was constructed.
    [[nodiscard]] const gamestate::GameStateSnapshot &before() const
    {
        return *snapshot;
    }

private:
    Server_Game *game;
    std::unique_ptr<const gamestate::GameStateSnapshot> snapshot;
    std::shared_ptr<const KeptUndoHistory> history;
};

[[nodiscard]] bool anyManaHistory(Server_Game *game);
/// The players who have mana to undo and can't: Undo mana refuses the newest.
[[nodiscard]] QSet<int> playersWithStuckMana(Server_Game *game);

/// How one undo command treats the payments of what it takes off the stack.
struct PaymentUndo
{
    /// Goes back to a point: mana made or spent after a payment came after that point too, so it goes as well.
    bool rewind = false;
    /// playersWithStuckMana before the first step, which can already change the answer; filled in when missing.
    std::optional<QSet<int>> stuckPlayers;
    /// Set when an entry had a payment to take back.
    bool seen = false;
};

/// Applies a Snapshot entry's reverse delta. Empty on success, else why it was refused.
QString undoEntry(Server_Game *game, const ResolveRecord &entry, const PaymentUndo &payments = {});

/// #3746: undoEntry, and with it takes back the payments for the spells and abilities it takes
/// off the stack: a payment makes no entry, so it would be left behind and block Undo mana. Empty on success, else why
/// it was refused, and then nothing has changed. A payment that can't be taken back while its player's Undo mana is
/// stuck too is left behind, and the players are told.
QString
undoEntryWithPayments(Server_Game *game, const ResolveRecord &entry, PaymentUndo &payments, GameEventStorage &ges);

} // namespace undoentries

#endif
