#ifndef SERVER_TURN_SERVICE_H
#define SERVER_TURN_SERVICE_H

#include <QList>
#include <QSet>
#include <QString>
#include <QtGlobal>

class Server_Game;
class GameEventStorage;
class Server_AbstractParticipant;
class Server_AbstractPlayer;
class Server_Player;

/// SKIP-PHASE: which occurrences of a step or phase a `SkipPhase` effect skips.
enum class PhaseSkipSpan
{
    NextOne,         ///< the next one, whichever turn it comes in
    NextOneThisTurn, ///< the next one, forgotten when the turn ends
    WholeTurn,       ///< every one for the rest of this turn
    WholeNextTurn    ///< every one of the player's next turn, not of the current one
};

/// #4657 slice 3: turn, phase and turn-control methods (the data stays in Server_Game and RulesState; Server_Game emits
/// the signals).
class TurnService
{
public:
    explicit TurnService(Server_Game &_game) : game(_game)
    {
    }
    static bool isMainPhase(int phase);
    /// CR 722: the player controlling @p playerId's turn right now, or -1.
    int turnControllerOf(int playerId) const;
    bool controlsTurnOf(const Server_AbstractParticipant *viewer, int playerId) const;
    /// CR 722.2: the player whose turn @p viewer controls right now (whose view @p viewer also gets), or -1.
    int turnControlledBy(const Server_AbstractParticipant *viewer) const;
    /// The seat @p controller may act for because it controls that player's turn, else null.
    Server_AbstractParticipant *turnControlledSeat(const Server_AbstractParticipant *controller, int playerId) const;
    /// CR 722: @p controllerId controls @p playerId's next turn. Returns the entry's serial.
    int setPendingTurnControl(int playerId, int controllerId, bool combatOnly = false);
    bool pendingTurnControlCombatOnly(int playerId) const;
    /// CR 722: true while the control of @p playerId's turn in progress covers only its combat phase.
    bool turnControlIsCombatOnly(int playerId) const;
    int pendingTurnControlSerial(int playerId) const;
    int pendingTurnController(int playerId) const;
    /// CR 722: @p playerId left the game or conceded: forgets the turn control it controls or is controlled by, now
    /// and pending. True if anything changed (the caller resends the state).
    bool dropTurnControlOf(int playerId);
    /// Undo of setPendingTurnControl: puts the entry it replaced back (serial 0: there was none).
    void restorePendingTurnControl(int playerId, int controllerId, int serial, bool combatOnly = false);
    int getActivePlayer() const;
    int getTurnNumber() const;
    /// S2a2: how many turns @p playerId has taken (Forge `Count$YourTurns`), extra turns included.
    int getTurnsTaken(int playerId) const;
    /// Whether the current turn is an extra turn (Forge `Condition$ ExtraTurn`).
    bool isExtraTurn() const;
    int getActivePhase() const;
    void setActivePlayer(int newPlayer);
    /// @p turnChange: the phase is being left as part of a turn change, so the phase that is ending belonged to
    /// `turnChange.outgoingPlayer`, not to the player set as active first.
    void setActivePhase(int newPhase, bool turnChange = false);
    /// Ends the turn. Commander rules: cleanup runs once and holds the turn while the active player's hand is over
    /// their limit (see handSizeHeldPlayer()), unless @p force (a judge's pass) says to go on anyway. Any ruleset:
    /// a trigger offered in the cleanup step also holds the turn until it is dealt with (CR 514.3a).
    void nextTurn(bool force = false);

private:
    friend class Server_Game;

    /// Offers the Phase triggers of every phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not offered
    /// yet this turn; going backward only reaches @p toPhase itself. Sends its own events, like the end-step hooks.
    void offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId);
    /// Offers the TurnBegin triggers of the turn that just began (Mode$ TurnBegin), statics included.
    void offerTurnBeginTriggers();
    /// Sends a PHASE_STOP notice for every stopped phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not
    /// sent yet this turn (backward reaches only @p toPhase), to each stopper and the active player. Nothing waits.
    void notifyPhaseStops(int fromPhase, int toPhase);
    /// REPL-UNTAP: marks the active player's tapped permanents that a supported `Event$ Untap` replacement line keeps
    /// tapped as "doesn't untap" for the untap step (their untap-all skips them), and later takes the mark off again.
    void phaseInActivePlayer();
    void untapActivePlayer();
    /// Lets the steps @p firstPhase..@p lastPhase offer their triggers and stops again (an extra phase began).
    void forgetPhasesReached(int firstPhase, int lastPhase);
    /// At a turn change, with the new active player set: drops the skips that ended with the turn and starts the
    /// WholeNextTurn ones of the new active player.
    void turnOverPhaseSkips();
    /// Uses a skip of the active player when moving from @p origin to @p newPhase enters or passes a step or phase
    /// they skip. Returns the last phase of what is skipped and sets @p redirect when the move lands in it; -1 when
    /// no skip applies.
    int takePhaseSkip(int origin, int newPhase, bool *redirect = nullptr);
    /// Where a move to @p intendedPhase really ends up, after inserted extra phases and skipped ones.
    int redirectPhase(int intendedPhase);

    Server_Game &game;
};

#endif
