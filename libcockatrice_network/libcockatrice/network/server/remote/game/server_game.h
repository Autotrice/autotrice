/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#ifndef SERVERGAME_H
#define SERVERGAME_H

#include "../server_response_containers.h"
#include "effect_duration.h"
#include "libcockatrice/protocol/pb/game_event_context.pb.h"
#include "server_card_effects.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_enter_copy.h"
#include "server_play_permissions.h"
#include "server_prompt.h"
#include "server_sba.h"
#include "server_trigger_offers.h"
#include "server_turn_hooks.h"

#include <utility>

// IWYU pragma: keep
// ServerInfo_Game is passed by value to the gameInfoChanged() signal, so the
// moc-generated code needs the complete type.
#include "server_gap_recorder.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QRecursiveMutex>
#include <QScopedPointer>
#include <QSet>
#include <QString>
#include <QtGlobal>
#include <atomic>
#include <functional>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_game.pb.h>
#include <memory>
#include <optional>
#include <qtmetamacros.h>

class QTimer;
class GameEventContainer;
class GameReplay;
class Server_Room;
class Server_AbstractPlayer;
class Server_Card;
class Server_ArrowTarget;
class ServerInfo_Prompt;
class Server_AbstractParticipant;
class ServerInfo_User;
class ServerInfo_Game;
class Server_AbstractUserInterface;
class Event_GameStateChanged;
class Server_DeckValidationStrategy;
class Server_GameLifecycleStrategy;
class Server_MatchResultStrategy;
namespace google
{
namespace protobuf
{
class Message;
} // namespace protobuf
} // namespace google
struct GameConfig;
struct GameRoleInfo;

/// A card on some player's stack zone. Card ids are per player, so the pair is the identity.
struct StackRef
{
    int playerId = -1;
    int cardId = -1;
    bool operator==(const StackRef &other) const
    {
        return playerId == other.playerId && cardId == other.cardId;
    }
};

/// TOKEN-ATEOT: `AtEOT$` on a Token, Animate, Pump or CopyPermanent link: something done to a permanent at a later
/// moment (a delayed trigger, CR 603.7). Kept by Server_Game by object, never in the card: the duty follows the
/// permanent through a change of controller (CR 603.7c) and is dropped when it leaves the battlefield (CR 400.7).
struct EndStepDuty
{
    int playerId = -1; ///< whose battlefield the permanent was on when the duty was made
    int cardId = -1;
    const Server_Card *card = nullptr; ///< the permanent's identity; a card that left and came back is not this object
    int action = 0; ///< a rules::TokenEffect::EndStep value: what is done (Exile/Sacrifice/Destroy) and when
    bool madeInEndStep = false; ///< made during an end step: it waits for the next one
    QString source;             ///< the name of the card that made the token, for the game state
    /// Set by addEndStepDuty. creatorId: the player the duty belongs to ("your"); only they can sacrifice the permanent
    /// (CR 701.21a) and a duty of a player who left the game never runs (CR 800.4a). object / zoneChanges: the same
    /// permanent as long as the pointer is alive and the count of its zone changes is unchanged.
    int creatorId = -1;
    int zoneChanges = 0;
    QPointer<QObject> object;

    /// What the duty does.
    enum class What
    {
        Exile,
        Sacrifice,
        Destroy
    };
    What what() const;
    /// The moment it is due: an end step (anyone's, or the creator's) or end of combat or the creator's upkeep.
    enum class When
    {
        EndStep,
        YourEndStep,
        EndOfCombat,
        YourUpkeep
    };
    When when() const;
};

class Server_Game : public QObject
{
    Q_OBJECT
    friend struct SimGameAccess; // tests/sim/sim_runner reads the reconnect snapshot
private:
    mutable std::unique_ptr<gaplog::GapRecorder> gapRecorderPtr;
    int gapFlushDeadline = -1;
    Server_Room *room;
    int nextPlayerId;
    std::atomic<qint64> nextArrowId = 1;
    int hostId;
    ServerInfo_User *creatorInfo;
    QMap<int, Server_AbstractParticipant *> participants;
    // Seating/turn order as an ordered list of player ids. Player ids themselves
    // are stable for the lifetime of the participant; shuffling or reordering
    // only permutes this list so old clients, ISL routes and persistent
    // references (all keyed by player id) keep working.
    QList<int> seatOrder;
    QSet<QString> allPlayersEver, allSpectatorsEver;
    bool gameStarted;
    bool gameClosed;
    int gameId;
    QString description;
    QString password;
    int maxPlayers;
    QList<int> gameTypes;
    int activePlayer, activePhase;
    int turnNumber = 0; ///< turns the current game has had, the current one included (0 before the first)
    /// Winner of the start-of-game d20 roll-off; the first nextTurn() starts with them, then it is cleared.
    int rolledFirstPlayer = -1;
    bool onlyBuddies, onlyRegistered;
    bool spectatorsAllowed;
    bool spectatorsNeedPassword;
    bool spectatorsCanTalk;
    bool spectatorsSeeEverything;
    int startingLifeTotal;
    bool shareDecklistsOnLoad;
    bool shufflePlayers;
    bool commanderRules;
    bool automateCardEffects;
    bool prereleaseEvent;        ///< this game is a prerelease event lobby
    int prereleaseEventId = -1;  ///< for a prerelease match game: its event's lobby game id
    QStringList reservedPlayers; ///< when set, only these users may sit as players
    int drawOfferedBy = -1;      ///< a prerelease match: the player with a pending draw offer
    QList<ResolveRecord> resolveHistory;
    int resolvesRecorded = 0;
    std::optional<PendingResolve> pendingResolve;
    int nextPromptId = 1;
    CombatState combatState;
    // Game-wide stack order, bottom to top. Zones stay the owner of the cards; this only orders
    // them across players. Tracked, never enforced. Maintained by Server_CardZone's stack hooks.
    QList<StackRef> stackOrder;
    bool stackDirty = false;
    // The last stack card removed in this command, so a same-zone reorder keeps its global slot.
    bool hasLastRemovedStack = false;
    StackRef lastRemovedStack;
    int lastRemovedStackIndex = 0;
    /// Events of the command being processed that may trigger cards; offerTriggers() turns them into trigger
    /// offers once the command is finished.
    QList<TriggerEvent> pendingTriggerEvents;
    QList<QPair<int, int>> pendingCastChoices; ///< (player id, card id) of spells cast by the command being processed
    EnterPromptQueue enterPrompts;             ///< what permanents ask as they enter, and their held Entered events
    QSet<QPair<const QObject *, int>>
        manualTappedOnMove; ///< cards moved onto battlefield already tapped by player drag
    friend class EnterBatch;
    int resolveDepth = 0;                      ///< resolves recorded less those undone: the number of the last record
    int commandResolveDepth = 0;               ///< resolveDepth when the command being processed started
    bool resolveEntered = false;
    /// Per-player spells cast this turn, in cast order, for `ActivatorThisTurnCast$` triggers. Reset in
    /// setActivePlayer.
    QHash<int, QList<rules::SpellFacts>> spellsCastThisTurn;
    std::shared_ptr<rules::TurnHistory> turnHistory = std::make_shared<rules::TurnHistory>();
    /// The previous turn's history as it ended (undone casts already dropped), for the werewolf conditions. Empty
    /// before the first turn change.
    std::shared_ptr<const rules::TurnHistory> lastTurnHistory = std::make_shared<rules::TurnHistory>();
    QHash<QString, QPair<int, int>> effectOffers; ///< turn epoch and offers made, per Effect trigger
    std::shared_ptr<const rules::TurnHistory> historyAtCommandStart = turnHistory;
    int turnHistoryEpoch = 0; ///< bumped when a turn begins; a record of an earlier turn can't restore the history
    rules::TurnHistory &editTurnHistory();
    int counterActor = -1;
    serverrules::PlayPermissionBook playBook; ///< PLAY-PERMISSION: stored grants (statics are derived from the board)
    void recordTurnHistory(const TriggerEvent &event);
    static constexpr int MAX_TURN_CAST_HISTORY = 200;
    QHash<const QObject *, int> sagaReadAhead; ///< see noteSagaReadAhead
    bool sagaLoreWatchOpen = false;            ///< see setSagaLoreWatchOpen
    mutable QList<EndOfTurnBuff> eotBuffs;     ///< read through getEotBuffs(), which follows what moved
    QList<QPair<quintptr, EndOfTurnBuff>> departedTriggerBuffs;
    int nextEffectId = 0;
    QList<EffectStatic> effectStatics; ///< FX-S1: Effect statics until end of turn (server_effect_statics.h)
    /// D2 DURATION-EFFECTS: what the turn-ended hooks need to know about the change in progress. They run after
    /// activePlayer already holds the incoming player, so setActivePlayer captures the outgoing player and the number
    /// of the turn that is ending before it changes either.
    struct TurnChange
    {
        int outgoingPlayer = -1;
        int outgoingTurn = 0;
        QList<int> skippedSeats; ///< CR 800.4m: seats passed over on the way, in turn order
    };
    TurnChange turnChange;
    QList<int> pendingSkippedSeats; ///< set by nextTurn() for the setActivePlayer() it makes
    QList<int> seatHistory;         ///< seatOrder including the seats of players who left or conceded
    SbaState sbaState; ///< what the advisory state-based actions remember between commands (server_sba.h)
    Server_TurnHooks turnHooks;
    void registerTurnHooks();
    /// D4: runs the EndStepDuty entries due at @p moment, in one undoable record.
    void runDuties(DutyMoment moment);
    static constexpr int MAX_RESOLVE_HISTORY = 10;
    // Commander rules designations: the holder's player id, or -1. A designation whose holder left
    // while active goes to the next active player (rule 800.4a); pendingDesignations marks those.
    int monarchId = -1;
    int initiativeId = -1;
    QSet<int> pendingDesignations;
    // CR 702.131: non-exclusive per-player city's blessing; once gained it persists for the rest of the game.
    QSet<int> citysBlessingHolders;
    // Set once this turn's end-step hooks ran, so phase toggling or skipping the end step can't repeat them.
    bool endStepHandled = false;
    void runEndStepHooks();
    QList<EndStepDuty> endStepDuties; ///< TOKEN-ATEOT: see EndStepDuty
    /// Unearth duties whose permanent left the battlefield: runDuties takes one up again if an undo put that very
    /// object back (same zone-change count), and drops it when the card is gone.
    QList<EndStepDuty> departedUnearths;
    /// Bit n set once phase n's triggers were offered this turn, so going back to a phase doesn't offer it again.
    /// Reset in setActivePlayer, like endStepHandled. Which permanents trigger is read from the board each time.
    int offeredPhasesThisTurn = 0;
    /// State triggers (CR 603.8) already offered and whose condition has held since: the resolve count when the offer
    /// was last seen pending, or -1 once it was moved away unresolved (declined), which holds it back until the
    /// condition has been false. Server-only; entries are keyed by the source's zone-change count.
    QHash<QString, int> stateTriggerLatches;
    int stateTriggerResolvesSeen = 0;
    /// Offers the Phase triggers of every phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not offered
    /// yet this turn; going backward only reaches @p toPhase itself. Sends its own events, like the end-step hooks.
    void offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId);
    /// Per-player phase stops, bit n = phase n. Kept for the whole game; stops work with automation off too.
    QHash<int, quint32> phaseStops;
    /// Bit n set once phase n's stop notices went out this turn. Reset in setActivePlayer.
    int stopsNotifiedThisTurn = 0;
    /// Step auto-advance held back by something waiting (cockatrice-commander#640): the step it was held in and the turn
    /// (history epoch). Once nothing waits, any later command in that step of that turn finishes the hop.
    int heldHopPhase = -1;
    int heldHopEpoch = -1;
    /// COMBAT-UNDO: what the step hops after a combat damage deal change, while autoPassSteps is making them.
    std::shared_ptr<CombatAdvance> combatAdvance;
    /// Sends a PHASE_STOP notice for every stopped phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not
    /// sent yet this turn (backward reaches only @p toPhase), to each stopper and the active player. Nothing waits.
    void notifyPhaseStops(int fromPhase, int toPhase);
    static constexpr int UPKEEP_PHASE = 1;
    static constexpr int END_PHASE = 10;
    static constexpr int MAXIMUM_HAND_SIZE = 7;
    void runCleanupHooks(GameEventStorage &ges);
    /// UntapOtherPlayer statics: untaps what they name during the new active player's untap step (cards on the
    /// active player's own side untap through the player's own untap).
    void untapForOtherPlayerStatics();
    /// REPL-UNTAP: marks the active player's tapped permanents that a supported `Event$ Untap` replacement line keeps
    /// tapped as "doesn't untap" for the untap step (their untap-all skips them), and later takes the mark off again.
    void phaseInActivePlayer();
    void holdUntapRestricted();
    void releaseUntapHolds();
    QList<std::pair<int, int>> untapHolds; ///< (player id, card id) marked by holdUntapRestricted
    int inactivityCounter;
    int startTimeOfThisGame, secondsElapsed;
    bool firstGameStarted;
    bool turnOrderReversed;
    /// EXTRA-TURNS (CR 500.7): player ids of the extra turns still to take, the most recently added last. The next
    /// one taken is the back; each is popped as its turn starts.
    QList<int> extraTurnQueue;
    /// EXTRA-TURNS (CR 500.11): player id -> how many of their next turns they skip.
    QMap<int, int> turnsToSkip;
    /// The player whose regular (non-extra) turn came last; the seat order resumes after them once the extra turns
    /// are done. -1 before the first turn.
    int lastRegularTurnPlayer = -1;
    bool startingExtraTurn = false; ///< set while nextTurn() hands the turn to an extra-turn player
    /// EXTRA-PHASES: a still-pending `DB$/SP$ AddPhase` insertion, queued by effects/add_phase_handler.cpp.
    struct ExtraPhaseEntry
    {
        int id = 0;
        int afterPhase = -1;           ///< `AfterPhase$`: leaving this phase forward inserts the extra phase
        int startPhase = -1;           ///< `ExtraPhase$`: where the inserted phase begins
        int exitPhase = -1;            ///< where the inserted phase ends (== startPhase, except a whole extra combat)
        int followedByPhase = -1;      ///< `FollowedBy$` override, or -1 to resume wherever the game would have gone
        int remaining = 1;             ///< `NumPhases$` copies still to insert
        bool active = false;           ///< true while a copy is in progress (undo refuses once this has ever been true)
        int capturedResumePhase = -1;  ///< the phase the game was leaving `afterPhase` for, before the first redirect
        std::function<void()> onStart; ///< `ExtraPhaseDelayedTrigger$`: run as each inserted copy begins
    };
    QList<ExtraPhaseEntry> extraPhaseQueue;
    int nextExtraPhaseId = 1;
    bool extraPhasesDirty = false;
    /// Lets the steps @p firstPhase..@p lastPhase offer their triggers and stops again (an extra phase began).
    void forgetPhasesReached(int firstPhase, int lastPhase);
    /// Redirects @p intendedPhase to a queued AddPhase entry's start (or its resume target, once every copy has run)
    /// when the game is leaving @p fromPhase forward past that entry's `AfterPhase$`. Returns @p intendedPhase
    /// unchanged when nothing queued matches. @p redirect says what kind of move it was.
    struct ExtraPhaseRedirect
    {
        bool began = false; ///< an inserted copy begins (exitPhase is its last phase)
        int exitPhase = -1;
        int origin = -1; ///< the phase the move counts as coming from; -1 when the phase moved to starts anew
    };
    int takeExtraPhaseRedirect(int fromPhase, int intendedPhase, ExtraPhaseRedirect &redirect);
    /// The onStart of the copy takeExtraPhaseRedirect just began, until setActivePhase has run it.
    std::function<void()> startingExtraPhase;

public:
    /// SKIP-PHASE: which occurrences of a step or phase a `SkipPhase` effect skips.
    enum class PhaseSkipSpan
    {
        NextOne,         ///< the next one, whichever turn it comes in
        NextOneThisTurn, ///< the next one, forgotten when the turn ends
        WholeTurn,       ///< every one for the rest of this turn
        WholeNextTurn    ///< every one of the player's next turn, not of the current one
    };

private:
    /// SKIP-PHASE (CR 500.11): the steps and phases players still have to skip, queued by
    /// effects/extra_turn_handler.cpp and used by setActivePhase when the player's turn gets to one.
    struct PhaseSkipEntry
    {
        int id = 0;
        int playerId = -1;
        int firstPhase = -1; ///< the skipped step, or the first step of the skipped phase
        int lastPhase = -1;
        PhaseSkipSpan span = PhaseSkipSpan::NextOne;
        bool live = true;  ///< false while a WholeNextTurn entry waits for that turn
        bool used = false; ///< skipped something already (only entries that skip several stay after that)
    };
    QList<PhaseSkipEntry> phaseSkips;
    int nextPhaseSkipId = 1;
    /// At a turn change, with the new active player set: drops the skips that ended with the turn and starts the
    /// WholeNextTurn ones of the new active player.
    void turnOverPhaseSkips();
    /// Uses a skip of the active player when moving from @p origin to @p newPhase enters a step or phase they skip.
    /// Returns the last phase number of what is skipped, or -1.
    int takePhaseSkip(int origin, int newPhase);
    /// Where a move to @p intendedPhase really ends up, after inserted extra phases and skipped ones.
    int redirectPhase(int intendedPhase);
    QDateTime startTime;
    QTimer *pingClock;
    QList<GameReplay *> replayList;
    GameReplay *currentReplay;

    QScopedPointer<Server_DeckValidationStrategy> deckValidationStrategy;

    QScopedPointer<Server_GameLifecycleStrategy> lifecycleStrategy;

    QScopedPointer<Server_MatchResultStrategy> matchResultStrategy;

    friend class StackOrderTest_StateEventsCarryTheOrder_Test;
    /// The rules part of a game state event, shared by the state broadcast and the join/reconnect snapshot: turn
    /// direction, stack order, last resolve, the pending prompt (its choices only for the responder or an omniscient
    /// recipient) and combat.
    void fillRulesGameState(Event_GameStateChanged &event,
                            const Server_AbstractParticipant *recipient,
                            bool omniscient) const;
    Event_GameStateChanged
    createGameStateChangedEvent(Server_AbstractParticipant *recipient, bool omniscient, bool withUserInfo) const;
    QList<Server_AbstractParticipant *> getParticipantsInSeatOrder() const;
    void reseatPlayers(const QList<Server_AbstractParticipant *> &orderedParticipants, bool randomized);
    void storeGameInformation();
    bool canSeePrivateEventsFor(const Server_AbstractParticipant *participant, int privatePlayerId) const;
signals:
    void sigStartGameIfReady(bool override);
    void gameInfoChanged(ServerInfo_Game gameInfo);
private slots:
    void pingClockTimeout();
    void doStartGameIfReady(bool forceStartGame = false);

public:
    mutable QRecursiveMutex gameMutex;
    Server_Game(const GameConfig &config, Server_Room *parent);
    ~Server_Game() override;
    Server_Room *getRoom() const
    {
        return room;
    }
    void getInfo(ServerInfo_Game &result) const;
    int getHostId() const
    {
        return hostId;
    }
    ServerInfo_User *getCreatorInfo() const
    {
        return creatorInfo;
    }
    bool getGameStarted() const
    {
        return gameStarted;
    }
    int getPlayerCount() const;
    /// Total cards across all players' zones. Takes gameMutex itself.
    int getCardsInGame() const;
    int getSpectatorCount() const;
    QMap<int, Server_AbstractPlayer *> getPlayers() const;
    Server_AbstractPlayer *getPlayer(int id) const;
    const QMap<int, Server_AbstractParticipant *> &getParticipants() const
    {
        return participants;
    }
    /// The seats including those of players who have left; empty while nobody has.
    QList<int> getSeatHistory() const
    {
        return seatHistory;
    }
    QList<int> getSeatOrder() const
    {
        return seatOrder;
    }
    int getGameId() const
    {
        return gameId;
    }
    QString getDescription() const
    {
        return description;
    }
    QString getPassword() const
    {
        return password;
    }
    int getMaxPlayers() const
    {
        return maxPlayers;
    }
    bool getSpectatorsAllowed() const
    {
        return spectatorsAllowed;
    }
    bool getSpectatorsNeedPassword() const
    {
        return spectatorsNeedPassword;
    }
    bool getSpectatorsCanTalk() const
    {
        return spectatorsCanTalk;
    }
    bool getSpectatorsSeeEverything() const
    {
        return spectatorsSeeEverything;
    }
    int getStartingLifeTotal() const
    {
        return startingLifeTotal;
    }
    bool getShareDecklistsOnLoad() const
    {
        return shareDecklistsOnLoad;
    }
    bool getShufflePlayers() const
    {
        return shufflePlayers;
    }
    void linkCommanderDamageCounters();
    bool getCommanderRules() const
    {
        return commanderRules;
    }
    bool getAutomateCardEffects() const
    {
        return automateCardEffects;
    }
    /// GAP-LOG: this game's aggregate of places automation fell back to manual (server_gap_recorder.h).
    gaplog::GapRecorder &gapRecorder() const
    {
        if (!gapRecorderPtr) {
            gapRecorderPtr = std::make_unique<gaplog::GapRecorder>();
        }
        return *gapRecorderPtr;
    }
    /// Debounce window (seconds) before newly recorded in-game gaps flush with `end_reason: "live"`.
    static constexpr int GAP_LIVE_FLUSH_DELAY_SECONDS = 30;
    /// Hands the aggregate to the server's gap sink. @p reason is `live`, `ended`, or `shutdown`.
    void flushGaps(const QString &reason);
    /// GAP-LOG: the per-server salt for pseudonymous player keys (empty when recording is off).
    QByteArray gapSalt() const;
    void pushResolveRecord(const ResolveRecord &record)
    {
        ++resolvesRecorded;
        ++resolveDepth;
        resolveHistory.append(record);
        if (!resolveHistory.last().turnHistoryBefore) {
            resolveHistory.last().turnHistoryBefore = historyAtCommandStart;
            resolveHistory.last().turnHistoryEpoch = turnHistoryEpoch;
        }
        while (resolveHistory.size() > MAX_RESOLVE_HISTORY) {
            resolveHistory.removeFirst();
        }
    }
    /// The resolve waiting for an answer, or nullptr. Manual play is never blocked by it.
    const PendingResolve *getPendingResolve() const
    {
        return pendingResolve ? &*pendingResolve : nullptr;
    }
    int newPromptId()
    {
        return nextPromptId++;
    }
    int promptDeadline() const;
    /// Stores @p pending and tells the table: the responder gets the options, others a stripped copy.
    void openPrompt(const PendingResolve &pending, GameEventStorage &ges);
    /// Ends the pending prompt (does nothing without one) and tells the table. @p reason is an
    /// Event_PromptClosed::Reason; a non-empty @p why also logs a RESOLVE_REFUSED notice.
    void closePrompt(int reason, const QString &why, GameEventStorage &ges);
    /// Cancels the pending prompt when @p playerId is its caster or responder (left or conceded).
    void cancelPromptFor(int playerId, GameEventStorage &ges);
    void fillPrompt(ServerInfo_Prompt *out, const PendingResolve &pending, bool withOptions) const;
    CombatState &getCombat()
    {
        return combatState;
    }
    const CombatState &getCombat() const
    {
        return combatState;
    }
    /// How many resolve records were ever pushed; a command that grew it made the last record.
    QHash<QString, int> &getStateTriggerLatches()
    {
        return stateTriggerLatches;
    }
    /// Offers every state trigger whose condition holds and that has no instance pending.
    void offerStateTriggers(GameEventStorage &ges);
    int getResolvesRecorded() const
    {
        return resolvesRecorded;
    }
    /// Adds stack offers (player id, stack card id) made right after a resolve to its record, so undo withdraws them.
    void addOffersToLastResolve(const QList<QPair<int, int>> &offers)
    {
        if (!resolveHistory.isEmpty()) {
            resolveHistory.last().offeredTokens.append(offers);
        }
    }
    /// The number of the last resolve record; undoing it gives the number back.
    int getResolveDepth() const
    {
        return resolveDepth;
    }
    /// The number of the record the command being processed made, 0 when it made none.
    int getCommandResolveDepth() const
    {
        return resolveDepth > commandResolveDepth ? resolveDepth : 0;
    }
    /// Adds offers and undo steps to record @p number (getResolveDepth), if it is still in the history.
    void addToResolve(int number, const QList<QPair<int, int>> &offers, const QList<ResolveUndoStep> &steps)
    {
        const int index = int(resolveHistory.size()) - 1 - (resolveDepth - number);
        if (number > 0 && index >= 0 && index < resolveHistory.size()) {
            resolveHistory[index].offeredTokens.append(offers);
            resolveHistory[index].steps.append(steps);
        }
    }
    bool hasResolveHistory() const
    {
        return !resolveHistory.isEmpty();
    }
    const ResolveRecord &lastResolveRecord() const
    {
        return resolveHistory.last();
    }
    void popResolveRecord()
    {
        if (!resolveHistory.isEmpty()) {
            // Undoing a resolve takes back what it did to this turn's history, when the turn is still the same.
            const ResolveRecord &last = resolveHistory.last();
            if (last.turnHistoryBefore && last.turnHistoryEpoch == turnHistoryEpoch) {
                turnHistory = std::make_shared<rules::TurnHistory>(*last.turnHistoryBefore);
            }
            resolveHistory.removeLast();
            --resolveDepth;
            enterPrompts.dropUndone(this);
        }
    }
    void stackCardAdded(int playerId, int cardId);
    void stackCardRemoved(int playerId, int cardId);
    /// Drops every entry of one player (their stack zone was emptied or destroyed).
    void stackPurgePlayer(int playerId);
    /// Moves an existing entry to index (clamped); no effect if the card is not on a stack or index < 0.
    void setStackSlot(int playerId, int cardId, int index);
    /// Slot of a card in the global order, bottom to top, or -1.
    int globalStackIndexOf(int playerId, int cardId) const;
    const QList<StackRef> &getStackOrder() const
    {
        return stackOrder;
    }
    /// Emits one Event_StackChanged into ges if the order changed since the last flush.
    void flushRulesState(GameEventStorage &ges);
    /// Same, for changes outside a command: sends straight to the game.
    void flushRulesState();
    void clearResolveHistory()
    {
        resolveHistory.clear();
    }
    /// EVENT-CARD-AMOUNTS: fills @p event.facts with the subject card's last-known facts (as it is now, at event time)
    /// when the mode reads them (TriggeredCard$CardPower) and the event did not already carry them. Face-down cards,
    /// ZoneChanged moves of hidden cards and cards without a script stay blank.
    void captureEventCardFacts(TriggerEvent &event) const;
    /// Automated card effects: remembers an event of the command being processed.
    /// MODES-AT-CAST: a spell was cast (put on a stack from hand or command zone) in the command being processed.
    void noteCastForChoice(int playerId, int cardId)
    {
        pendingCastChoices.append({playerId, cardId});
    }
    /// MODES-AT-CAST: asks each spell cast by this command for its cast-time choices; call once the command is done.
    void openCastChoices(GameEventStorage &ges);
    void noteTriggerEvent(const TriggerEvent &event)
    {
        pendingTriggerEvents.append(event);
        captureEventCardFacts(pendingTriggerEvents.last());
        TriggerEvent &noted = pendingTriggerEvents.last();
        noted.subjectKey = quintptr(noted.subject.data());
        noted.damagedBy = turnHistory->damagedBy.value({noted.subjectKey, noted.subjectZoneChanges});
        if (noted.kind == rules::TriggerSpec::Event::CounterAddedOnce ||
            noted.kind == rules::TriggerSpec::Event::CounterAdded) {
            noted.counterPutter = counterActor >= 0 ? counterActor : noted.controllerId;
        }
        recordTurnHistory(event);
    }
    /// What happened this turn (rules/turn_history.h): kept only while card effects are automated, cleared when a turn
    /// begins. Shared and never changed in place once handed out, so a copy of the pointer is a snapshot.
    std::shared_ptr<const rules::TurnHistory> getTurnHistory() const
    {
        return turnHistory;
    }
    /// PLAY-PERMISSION: stored play grants, and the count of lands @p playerId has played this turn (in TurnHistory, so
    /// it resets with the turn). noteLandPlayed returns the new count; it counts nothing with automation off.
    serverrules::PlayPermissionBook &getPlayBook()
    {
        return playBook;
    }
    int noteLandPlayed(int playerId)
    {
        return automateCardEffects ? ++editTurnHistory().landPlays[playerId] : 0;
    }
    /// DAMAGED-BY: remembers for the rest of the turn that @p source damaged @p victim.
    void noteDamagedBy(QPair<quintptr, int> victim, QPair<quintptr, int> source)
    {
        if (!turnHistory->damagedBy.value(victim).contains(source)) {
            editTurnHistory().damagedBy[victim].append(source);
        }
    }
    /// Tallies a DamageDone event for the turn-history damage counts.
    void noteDamageTally(const TriggerEvent &event)
    {
        rules::TurnHistory &history = editTurnHistory();
        if (const QObject *source = event.subject.data()) {
            history.damageDoneBy[{quintptr(source), event.damageSourceZoneChanges}] += event.eventAmount;
        }
        if (event.damageToPlayer) {
            notePlayerDamage(event.damagedPlayerId, event.eventAmount, event.combatDamage);
        } else if (const QObject *victim = event.damagedCard.data()) {
            history.damageReceived[{quintptr(victim), event.damagedZoneChanges}] += event.eventAmount;
        }
    }
    void notePlayerDamage(int playerId, int amount, bool combat)
    {
        rules::TurnHistory &history = editTurnHistory();
        history.damageTaken[playerId] += amount;
        if (combat) {
            history.combatDamageTaken[playerId] += amount;
        }
    }
    void noteCountersAdded(const rules::TurnCounters &counters)
    {
        editTurnHistory().addCounters(counters);
    }
    /// The player whose spell or ability is resolving puts its counters; -1: the permanent's controller does.
    int setCounterActor(int playerId)
    {
        const int before = counterActor;
        counterActor = playerId;
        return before;
    }
    /// Remembers for the rest of the turn the noncombat damage a source dealt (`Count$NonCombatDamageThisTurn`).
    void noteNonCombatDamage(const rules::TurnDamage &damage)
    {
        editTurnHistory().addNonCombatDamage(damage);
    }
    /// ATTACKED-BY-SOURCE: remembers (or, undeclaring, forgets) for the rest of the turn that @p source declared an
    /// attack against @p playerId (`Target$ Player.attackedBySourceThisTurn`), and tracks per-player distinct
    /// opponents attacked this turn when @p attackerPlayerId >= 0.
    void noteAttackedPlayer(QPair<quintptr, int> source, int playerId, bool attacked, int attackerPlayerId = -1)
    {
        if (attacked) {
            editTurnHistory().attackedPlayersBySource[source].insert(playerId);
            if (attackerPlayerId >= 0 && attackerPlayerId != playerId) {
                editTurnHistory().attackedOpponentsByPlayer[attackerPlayerId][playerId].insert(source);
            }
        } else {
            editTurnHistory().attackedPlayersBySource[source].remove(playerId);
            if (attackerPlayerId >= 0) {
                auto &byDefender = editTurnHistory().attackedOpponentsByPlayer[attackerPlayerId];
                auto it = byDefender.find(playerId);
                if (it != byDefender.end()) {
                    it->remove(source);
                    if (it->isEmpty()) {
                        byDefender.erase(it);
                    }
                }
            }
        }
    }
    int getTurnHistoryEpoch() const
    {
        return turnHistoryEpoch;
    }
    /// Restores @p snapshot when it belongs to the current turn (used by mana-sacrifice undo).
    void restoreTurnHistory(const std::shared_ptr<const rules::TurnHistory> &snapshot, int epoch)
    {
        if (snapshot && epoch == turnHistoryEpoch) {
            turnHistory = std::make_shared<rules::TurnHistory>(*snapshot);
        }
        enterPrompts.dropUndone(this);
    }
    /// A command is about to run: remembers the history so a resolve it records can give it back on undo.
    void markCommandStart()
    {
        historyAtCommandStart = turnHistory;
        commandResolveDepth = resolveDepth;
    }
    /// Cards @p playerId drew (any path); the undo of a draw takes them back with @p undo.
    /// Life @p playerId gained where no LifeGained event is noted (an effect's gain); the history counts it.
    void noteLifeGained(int playerId, int amount);
    void noteCardsDrawn(int playerId, int count, bool undo = false);
    /// Automated sacrifice of a permanent by @p playerId (with last-known @p facts and @p ownerId).
    void noteSacrificed(int playerId, int ownerId, const rules::CardFacts &facts);
    /// THIS-TURN-ENTERED: @p card entered its zone this turn, from zone @p from (empty: from no zone, as a token).
    void noteCardEntered(const QObject *card, const QString &from);
    /// A token was created in @p zoneName for @p playerId: a turn-history entry from no zone (`ThisTurnEntered_*`).
    void noteTokenCreated(const Server_Card *card, const QString &zoneName, int playerId);
    /// Automated card effects: records a spell cast by @p playerId this turn and returns the snapshot up to and
    /// including this cast (used by `ActivatorThisTurnCast$` triggers). Bounded per player per turn.
    QList<rules::SpellFacts> recordSpellCast(int playerId, const rules::SpellFacts &spell)
    {
        QList<rules::SpellFacts> &history = spellsCastThisTurn[playerId];
        if (history.size() < MAX_TURN_CAST_HISTORY) {
            history.append(spell);
        }
        return history;
    }
    /// Werewolf conditions, read at an upkeep: no spell was cast last turn / some player cast two or more.
    bool noSpellsCastLastTurn() const
    {
        return lastTurnHistory->casts.isEmpty() && !lastTurnHistory->castsTruncated;
    }
    bool aPlayerCastTwoSpellsLastTurn() const
    {
        if (lastTurnHistory->castsTruncated) {
            return true; // hundreds of casts: some player cast two
        }
        QHash<int, int> perPlayer;
        for (const rules::TurnCast &cast : lastTurnHistory->casts) {
            if (++perPlayer[cast.casterId] >= 2) {
                return true;
            }
        }
        return false;
    }
    void clearTriggerEvents()
    {
        pendingTriggerEvents.clear();
        manualTappedOnMove.clear();
        enterPrompts.clearRefusedPlans();
    }
    /// Hands over the events of the command being processed noted so far (for a command that offers some of them
    /// itself, such as confirming attackers) and forgets them.
    QList<TriggerEvent> takeTriggerEvents()
    {
        QList<TriggerEvent> events;
        events.swap(pendingTriggerEvents);
        return events;
    }
    /// Puts back events taken with takeTriggerEvents, which the turn history has already counted.
    void setTriggerEvents(const QList<TriggerEvent> &events)
    {
        pendingTriggerEvents = events;
    }
    /// A Read ahead Saga resolved its chapter choice during this command: chapters before @p firstChapter (0-based)
    /// are skipped, not offered, when its lore counters go up. Forgotten when the next command starts.
    void noteSagaReadAhead(const QObject *saga, int firstChapter)
    {
        sagaReadAhead.insert(saga, firstChapter);
    }
    int sagaReadAheadOf(const QObject *saga) const
    {
        return sagaReadAhead.value(saga, 0);
    }
    void clearSagaReadAhead()
    {
        sagaReadAhead.clear();
    }
    /// A SagaLoreWatch has taken its snapshot and not yet offered: lore counters added now get their chapters
    /// offered by it, so whoever adds them must not offer those chapters a second time.
    void setSagaLoreWatchOpen(bool open)
    {
        sagaLoreWatchOpen = open;
    }
    bool getSagaLoreWatchOpen() const
    {
        return sagaLoreWatchOpen;
    }
    /// Remembers @p card, which just entered its mover's battlefield from another zone.
    /// A target was chosen for @p spell (an arrow from it to @p target, @p priorTargets already chosen): the point at
    /// which "whenever you cast a spell that targets ..." (TargetsValid$) triggers are judged and offered.
    void
    noteSpellTargeted(Server_Card *spell, Server_ArrowTarget *target, const QList<Server_ArrowTarget *> &priorTargets);
    void noteEntered(QObject *card);
    /// True when @p card entered via a manual move already tapped on arrival (not by an automated card effect).
    bool wasManuallyTappedOnMove(const QObject *card, int zoneChanges) const
    {
        return manualTappedOnMove.contains({card, zoneChanges});
    }
    /// TRIGGER-MODES-4: a Room on a battlefield showing a door that was still locked has that door unlocked (recorded
    /// on the card) and a DoorUnlocked event is noted. Does nothing off the battlefield, for a card that is not a Room
    /// split card, for a showing half that is unknown or already unlocked, or with card effects not automated.
    void noteDoorUnlocked(QObject *card);
    /// TRIGGER-MODES-5: a double-faced permanent on a battlefield now shows a different face than @p oldFace (its
    /// AttrActiveFace as it was, empty for the front). Notes a Transformed event. Does nothing for a face-down
    /// permanent, a token or copy, a card that is not a two-faced transforming card (a Room or split card), an
    /// unchanged face, or with card effects not automated.
    void noteTransformed(QObject *card, const QString &oldFace);
    /// Remembers an event about @p card (a Server_Card) as it is now, e.g. it became tapped or targeted.
    /// @p originZone (LandPlayed: the zone the land was played from) and @p counterType (CounterAddedOnce: the kind put
    /// on).
    void noteCardEvent(rules::TriggerSpec::Event kind,
                       QObject *card,
                       int sourceControllerId = -1,
                       QObject *sourceCard = nullptr,
                       const QString &originZone = QString(),
                       const QString &counterType = QString(),
                       int amount = -1);
    /// Remembers that @p card, a Server_Card now in @p playerId's graveyard, was discarded from that player's hand by
    /// an effect or cycling. Nothing when automation is off. A card moved from hand to graveyard by hand is not noted.
    void noteDiscard(QObject *card, int playerId);
    /// Remembers that @p card, a Server_Card still on @p controllerId's battlefield, is about to be sacrificed by an
    /// effect or a mana ability's cost. Call before the move, while it is still what it was. Nothing when automation is
    /// off.
    void noteSacrificed(QObject *card, int controllerId);
    /// Remembers that @p card was tapped for mana by @p playerId, adding the letters @p produced. Nothing when
    /// automation is off.
    void noteTappedForMana(QObject *card, int playerId, const QString &produced);
    /// Remembers an event that happened to a player (drew a card, gained or lost life). Nothing when automation is off.
    void notePlayerEvent(rules::TriggerSpec::Event kind, int playerId, int amount = -1);
    void clearEntered()
    {
        clearTriggerEvents();
    }
    /// The cards that entered their mover's battlefield during the command being processed.
    QList<QPointer<QObject>> enteredCards() const;
    /// Applies the self enter-state replacements (enters tapped, doesn't untap) of the cards that entered. Run before
    /// offerTriggers so the offers see the final state.
    void applyEnterReplacements(GameEventStorage &ges);
    /// CR 603.6: brings the statics up to date and reads the facts of the cards that entered again, as they are now.
    void refreshEnteredFacts(GameEventStorage &ges);
    EnterPromptQueue &getEnterPrompts()
    {
        return enterPrompts;
    }
    /// EnterPromptQueue::advance: finishes the entry of each card whose question is settled, then asks the next one
    /// once no prompt is open.
    void openDeferredEnterPrompt(GameEventStorage &ges);
    /// Applies the player's answer to a "pay N life or enter tapped" replacement prompt (pending.enterTapUnlessLife),
    /// or to a "reveal a card from your hand or enter tapped" one (pending.enterTapUnlessReveal, SNARL).
    Response::ResponseCode
    answerEnterTapUnlessLife(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// Takes the Entered event of @p card out of the command being processed, so its enters triggers wait; none when it
    /// did not enter. The cards that entered together are still each other's batch afterwards.
    std::optional<TriggerEvent> takeEnteredEvent(const QObject *card);
    /// A Resolve put a permanent spell onto the battlefield: the command handler then applies its enters
    /// replacements and offers its enters triggers, as it does after a move by hand. Cleared by takeResolveEntered().
    void noteResolveEntered()
    {
        resolveEntered = true;
    }
    bool takeResolveEntered()
    {
        return std::exchange(resolveEntered, false);
    }
    /// Puts a token on the controller's stack for each supported self-enters or self-dies trigger of the
    /// remembered events, then forgets them. Nothing runs until the controller resolves the token.
    void offerTriggers(GameEventStorage &ges, QList<QPair<int, int>> *created = nullptr);
    /// Remembers a ChangesZoneAll batch. Cards one command moves from and to the same zone names in several calls
    /// (an effect moving a graveyard one card at a time) are one batch.
    void noteZoneBatch(const TriggerEvent &batch);
    /// Offers the automated-command events (ChangesZoneAll, ZoneChanged, Discarded, Cycled, LifeLost, Untaps, a
    /// created token entering) and forgets every other event. Appends created (playerId, cardId) offers to
    /// @p createdOut when provided.
    void offerZoneBatches(GameEventStorage &ges, QList<QPair<int, int>> *createdOut = nullptr);
    bool isTurnOrderReversed() const
    {
        return turnOrderReversed;
    }
    /// Commander rules: designation is a Command_SetDesignation::Designation value.
    int getDesignationHolder(int designation) const;
    void setDesignationHolder(int designation, int playerId, GameEventStorage &ges);
    /// CR 702.131: non-exclusive per-player city's blessing designation.
    bool hasCitysBlessing(int playerId) const;
    QSet<int> getCitysBlessingHolders() const;
    void setCitysBlessing(int playerId, bool has, GameEventStorage &ges);
    void clearAllCitysBlessing(GameEventStorage &ges);
    /// Commander rules: hands a leaving or conceding player's designations on (rule 800.4a).
    void passDesignationsFrom(int playerId, GameEventStorage &ges);
    Response::ResponseCode
    checkJoin(ServerInfo_User *user, const QString &_password, const GameRoleInfo &roleInfo, bool overrideRestrictions);
    bool containsUser(const QString &userName) const;
    void addPlayer(Server_AbstractUserInterface *userInterface,
                   ResponseContainer &rc,
                   const GameRoleInfo &roleInfo,
                   bool broadcastUpdate = true);
    void removeParticipant(Server_AbstractParticipant *participant, Event_Leave::LeaveReason reason);
    void removeArrowsRelatedToPlayer(GameEventStorage &ges, Server_AbstractPlayer *player);
    void unattachCards(GameEventStorage &ges, Server_AbstractPlayer *player);
    /// Recomputes everything the server derives from the board (today: P/T from additive statics) and
    /// adds the changes to @p ges. Does nothing unless the game automates card effects, has started and
    /// the server has a cardsfolder. Run after every command.
    void recomputeStatics(GameEventStorage &ges);
    /// After recomputeStatics: moves trusted zero-toughness creatures to their graveyards as one undo unit and
    /// sends the legend rule, zero toughness and unattached Aura notices (server_sba.h, runAdvisorySbas). Does
    /// nothing unless the game automates card effects. @p afterUndo is true for the command that undid a resolve.
    void applyAdvisorySbas(GameEventStorage &ges, bool afterUndo = false);
    SbaState &getSbaState()
    {
        return sbaState;
    }
    /// Until-end-of-turn buffs from automated Pump/PumpAll (see EndOfTurnBuff). Cleared when the turn changes,
    /// and a card's buffs are dropped when it leaves the battlefield.
    /// TOKEN-ATEOT: what the next end step does to tokens a Token link made (`AtEOT$`). Bookkeeping only: a duty whose
    /// token has left the battlefield does nothing and is dropped when the end step comes.
    const QList<EndStepDuty> &getEndStepDuties() const
    {
        return endStepDuties;
    }
    /// EndStepDuty::source of the exile that comes with Unearth (CR 702.84a), and the reason of its notice.
    static constexpr char UNEARTH_DUTY[] = "unearth";
    void addEndStepDuty(EndStepDuty duty);
    void removeEndStepDuty(int playerId, int cardId);
    /// Undo of a duty that ran: puts @p duty back exactly as it was (not re-timed by the phase it is put back in).
    void reinstateEndStepDuty(const EndStepDuty &duty);
    /// The duties due at @p moment (an end step: not ones made during it), removed from the list. A duty of a player
    /// who left the game is dropped here, never run (CR 800.4a).
    QList<EndStepDuty> takeDueEndStepDuties(DutyMoment moment);
    /// The permanent @p duty is about to act on, wherever it is now (null: it left the battlefield, or came back as a
    /// new object) and, in @p controller, the player who controls it now.
    Server_Card *endStepDutyCard(const EndStepDuty &duty, Server_Player **controller = nullptr) const;
    const QList<EndOfTurnBuff> &getEotBuffs() const
    {
        followBuffTargets(eotBuffs); // S5-1: a card may have moved earlier in this command
        return eotBuffs;
    }
    void addEotBuffs(const QList<EndOfTurnBuff> &buffs)
    {
        eotBuffs.append(buffs);
    }
    /// Removes one buff per entry of @p buffs (the exact ones, as an undo needs).
    void removeEotBuffs(const QList<EndOfTurnBuff> &buffs);
    /// @p cardKey (the leaving card's identity) lets a granted leaves-the-battlefield trigger outlive the buff for the
    /// one command that moved the card (see departedTriggerBuffs).
    void pruneEotBuffsOf(int playerId, int cardId, quintptr cardKey = 0);
    /// Buffs that granted triggers to a card that just left a battlefield, by the card's identity: the leaver's
    /// "when this dies" is judged from them. Transient (cleared once the command's triggers are offered).
    const QList<QPair<quintptr, EndOfTurnBuff>> &getDepartedTriggerBuffs() const
    {
        return departedTriggerBuffs;
    }
    void clearDepartedTriggerBuffs()
    {
        departedTriggerBuffs.clear();
    }
    /// PUMP-DURATIONS: whether the source of a `whileSource` buff still meets its condition.
    bool buffSourceHolds(const EndOfTurnBuff &buff) const;
    /// FX-S1: the statics of resolved Effects that last until end of turn (ids only; see EffectStatic). Read by the
    /// P/T, keyword and combat-restriction computes, dropped when the turn ends and when their source or
    /// controller leaves.
    const QList<EffectStatic> &getEffectStatics() const
    {
        return effectStatics;
    }
    /// Adds @p entry under a fresh id (FX-S3) and returns it.
    int addEffectStatic(EffectStatic entry)
    {
        entry.id = nextEffectId++;
        effectStatics.append(entry);
        return entry.id;
    }
    void removeEffectStatic(const EffectStatic &entry)
    {
        effectStatics.removeOne(entry);
    }
    void pruneEffectStatics();
    /// DELAY-S1: whether the offer of delayed trigger @p effectId is still on some stack.
    bool delayedOfferPending(int effectId) const;
    /// DELAY-S1: the delayed trigger @p id made its offer; it offers nothing more.
    void markEffectStaticFired(int id)
    {
        for (EffectStatic &entry : effectStatics) {
            if (entry.id == id && (entry.delayed || entry.oneOff)) {
                entry.fired = true;
            }
        }
    }
    void removeEffectStaticById(int id)
    {
        for (int i = effectStatics.size() - 1; i >= 0; --i) {
            if (effectStatics[i].id == id) {
                effectStatics.removeAt(i);
            }
        }
    }
    /// Total (power, toughness) the active buffs add to the card, and the keywords they grant it. The keyword list
    /// is what combat math should merge into the card's own keywords.
    void eotDeltaOf(int playerId, int cardId, int &power, int &toughness) const;
    QStringList eotKeywordsOf(int playerId, int cardId) const;
    /// PUMP-HIDDEN-KW: how many "power and toughness switched" buffs sit on the permanent (odd: switched, layer 7d).
    int eotPtSwitchesOf(int playerId, int cardId) const;
    /// ANIM-S1b: the base power and toughness the latest Animate buff on the card sets; false when none does.
    /// Only the sides a buff sets are written; @p bothSides (if given) tells whether power and toughness were both set.
    bool eotSetPtOf(int playerId, int cardId, int &power, int &toughness, bool *bothSides = nullptr) const;
    /// ANIM-S1b: the types Animate buffs add to the card.
    QStringList eotTypesOf(int playerId, int cardId) const;
    /// "+3/+3, Trample" for the card, or an empty string when no buff applies (ServerInfo_Card.eot_buffs).
    QString eotSummaryOf(int playerId, int cardId) const;
    /// ANIM-POLISH: runs the card's Animate type changes over @p types in the order they were made (layer 4: removals,
    /// then additions). Returns true when any buff changed the types.
    bool eotApplyTypes(int playerId, int cardId, QStringList &types) const;
    /// CONT-GRANTS-4: an Animate with `AddAllCreatureTypes$` is on the card (it counts as every creature type).
    bool eotAllCreatureTypesOf(int playerId, int cardId) const;
    /// ANIM-POLISH: runs the card's Animate colour changes over @p colors in order (layer 5). Returns true when any
    /// did.
    bool eotApplyColors(int playerId, int cardId, QStringList &colors, bool *overwrote = nullptr) const;
    /// Regeneration shields (EndOfTurnBuff::regenShield) on the card. A shield is consumed through
    /// effectsupport-style helpers in server_card_effects.cpp, and cleared with the other EOT buffs.
    int regenShieldsOf(int playerId, int cardId) const;
    /// REPL-S4: the damage the card's prevention shields (EndOfTurnBuff::preventAmount) would still prevent.
    int preventShieldOf(int playerId, int cardId) const;
    bool kickParticipant(int playerId);
    void startGameIfReady(bool forceStartGame);
    void stopGameIfFinished();
    void shufflePlayerSeats();
    void reorderPlayerSeats(const QList<QString> &orderedNames);
    int getActivePlayer() const
    {
        return activePlayer;
    }
    int getTurnNumber() const
    {
        return turnNumber;
    }
    /// D5 DURATION-SWEEP: ends every timed effect that is over at @p moment: until-end-of-turn buffs, effect statics
    /// and delayed triggers, and (after a TurnStart sweep) control gained for a turn. Each group that ends is announced
    /// in one notice and sent before the next ends, so @p ges comes back empty. TurnEnd and TurnStart are swept from
    /// the turn hooks, in that order, and include the seats of departed players the change passed over
    /// (turnEndMoments / turnStartMoments). EndOfCombat: see serverrules::expireEndOfCombatEffects.
    void sweepDurations(const serverrules::DurationMoment &moment, GameEventStorage &ges);
    /// The moments at which the turn that just ended ended, in order: the outgoing player's turn, then the turn of
    /// every departed seat passed over (CR 800.4m: it would have begun and is over at once). Valid inside turn hooks.
    QList<serverrules::DurationMoment> turnEndMoments() const
    {
        QList<serverrules::DurationMoment> moments{{serverrules::DurationMoment::TurnEnd, turnChange.outgoingPlayer,
                                                     turnChange.outgoingTurn}};
        for (int seat : turnChange.skippedSeats) {
            moments.append({serverrules::DurationMoment::TurnEnd, seat, turnNumber});
        }
        return moments;
    }
    /// The turns that began in the change, in order: each departed seat passed over, then the new active player's.
    QList<serverrules::DurationMoment> turnStartMoments() const
    {
        QList<serverrules::DurationMoment> moments;
        for (int seat : turnChange.skippedSeats) {
            moments.append({serverrules::DurationMoment::TurnStart, seat});
        }
        moments.append({serverrules::DurationMoment::TurnStart, activePlayer});
        return moments;
    }
    /// Bumped when each turn begins (PW-LOYALTY reads it for "once per turn").
    int getTurnEpoch() const
    {
        return turnHistoryEpoch;
    }
    /// ActivationLimit$ of an Effect's trigger (no permanent to count on): offers made this turn under @p key.
    int effectOfferCount(const QString &key) const
    {
        const auto it = effectOffers.constFind(key);
        return it != effectOffers.constEnd() && it->first == turnHistoryEpoch ? it->second : 0;
    }
    void addEffectOffer(const QString &key)
    {
        auto &entry = effectOffers[key];
        entry = {turnHistoryEpoch, (entry.first == turnHistoryEpoch ? entry.second : 0) + 1};
    }
    void removeEffectOffer(const QString &key, int epoch)
    {
        auto it = effectOffers.find(key);
        if (it != effectOffers.end() && it->first == epoch && it->second > 0) {
            --it->second;
        }
    }
    int getActivePhase() const
    {
        return activePhase;
    }
    void setActivePlayer(int newPlayer);
    void setActivePhase(int newPhase);
    /// Step auto-advance (not priority auto-pass): after a hand draw in the draw step, a confirm of the attackers or
    /// blockers, or combat damage, moves on to the next step when nothing waits on a player; unconfirming moves back.
    /// Only with automated card effects. @p handDraw is true right after the active player drew by hand;
    /// @p combatConfirmed after a confirm or unconfirm of the combat (only then does it move back a step).
    /// A player's stop on the draw step or end of combat keeps the game there. Before the first step change the
    /// command's events queued in @p ges are sent, so clients see them before the new step.
    void autoPassSteps(GameEventStorage &ges, bool handDraw, bool combatConfirmed = false);
    /// COMBAT-UNDO: the capture of the step hops autoPassSteps is making after a combat damage deal (null otherwise).
    CombatAdvance *activeCombatAdvance() const
    {
        return combatAdvance.get();
    }
    /// Starts the capture before the first automatic hop out of the combat damage step, when the last resolve is the
    /// deal that put the game there; finishCombatAdvance ends it when autoPassSteps returns.
    void beginCombatAdvance();
    void finishCombatAdvance();
    /// Ties @p advance to the last resolve record.
    void attachCombatAdvance(const std::shared_ptr<CombatAdvance> &advance)
    {
        if (!resolveHistory.isEmpty()) {
            resolveHistory.last().advance = advance;
        }
    }
    /// Turn change: the snapshots of an earlier turn can never be used.
    void dropCombatAdvances()
    {
        for (ResolveRecord &record : resolveHistory) {
            record.advance.reset();
        }
        combatAdvance.reset();
    }
    /// COMBAT-UNDO: the rewind of an automatic step change. Sets the phase without any hook (no trigger offers, no
    /// stop notices, no expiry), gives back the per-turn "already offered / announced" bits, and tells the clients.
    void rewindStep(int phase, int offeredPhases, int stopsNotified, GameEventStorage &ges);
    /// Whether this turn's history was edited since @p snapshot was taken (an edit copies it, see editTurnHistory).
    bool turnHistoryChangedSince(const std::shared_ptr<const rules::TurnHistory> &snapshot) const
    {
        return turnHistory.get() != snapshot.get();
    }
    int getOfferedPhasesThisTurn() const
    {
        return offeredPhasesThisTurn;
    }
    int getStopsNotifiedThisTurn() const
    {
        return stopsNotifiedThisTurn;
    }
    /// Text that changes when a step change did more than move on: extra or skipped phases used, anything waiting.
    QString stepBookkeepingDigest() const;
    /// COMBAT-UNDO: put an expired effect back at the place it had in its list.
    void insertEffectStaticAt(int index, const EffectStatic &entry)
    {
        effectStatics.insert(qBound(0, index, int(effectStatics.size())), entry);
    }
    void insertEotBuffAt(int index, const EndOfTurnBuff &buff)
    {
        eotBuffs.insert(qBound(0, index, int(eotBuffs.size())), buff);
    }
    /// Whether a step auto-advance was held back in the current step of this turn by a trigger, stack item or prompt
    /// that no longer waits, so the hop should be finished now (cockatrice-commander#640).
    bool heldHopReady() const
    {
        return heldHopPhase >= 0 && heldHopPhase == activePhase && heldHopEpoch == turnHistoryEpoch &&
               !stepsWaitOnPlayer();
    }
    /// Whether a prompt, a stack item or an un-offered trigger event is waiting on a player.
    bool stepsWaitOnPlayer() const
    {
        return pendingResolve.has_value() || !stackOrder.isEmpty() || !pendingTriggerEvents.isEmpty();
    }
    /// The stops a player set (bit n = phase n); 0 for none.
    quint32 getPhaseStops(int playerId) const
    {
        return phaseStops.value(playerId, 0);
    }
    /// Replaces a player's stops; bits above the last phase are dropped.
    void setPhaseStops(int playerId, quint32 mask);
    qint64 generateArrowId();
    void removeArrows(int newPhase, bool force = false);
    /// A player's pass-turn: halts at the first skipped phase another player has a stop on, else nextTurn().
    /// Returns true when it halted.
    bool passTurn();
    void nextTurn();
    /// Uses up one skipped turn of @p playerId; true when there was one (the turn is not taken).
    bool takeSkippedTurn(int playerId);
    /// Commander rules: every player rolls a d20 at game start, ties among the highest reroll, and the
    /// winner takes the first turn (#145). Each roll is an ordinary Event_RollDie under the roller's id.
    /// Returns the winner's id; after MAX_FIRST_PLAYER_ROLLS tied rounds the earliest seat of the tie wins.
    int rollForFirstPlayer(const QList<int> &seatedIds, GameEventStorage &ges);
    static constexpr int MAX_FIRST_PLAYER_ROLLS = 20;
    int getSecondsElapsed() const
    {
        return secondsElapsed;
    }
    /// EXTRA-TURNS: queue @p count extra turns for @p playerId, taken after the current turn, most recent first.
    void addExtraTurns(int playerId, int count);
    /// Removes the @p count most recently queued extra turns of @p playerId (undo). False, changing nothing, when
    /// fewer are still queued (one of them already started).
    bool removeExtraTurns(int playerId, int count);
    /// Makes @p playerId skip their next @p count turns (extra turns included).
    void addTurnsToSkip(int playerId, int count);
    /// Undo of addTurnsToSkip; false, changing nothing, when fewer than @p count are left to skip.
    bool removeTurnsToSkip(int playerId, int count);
    const QList<int> &getExtraTurnQueue() const
    {
        return extraTurnQueue;
    }
    int getTurnsToSkip(int playerId) const
    {
        return turnsToSkip.value(playerId, 0);
    }
    /// EXTRA-PHASES: queues @p count copies of an extra phase (`ExtraPhase$` @p startPhase, exiting @p exitPhase)
    /// to insert the next @p count times the game leaves @p afterPhase forward (`AfterPhase$`), resuming at
    /// @p followedByPhase (-1 = wherever the game would otherwise have gone) once they are all used. Cleared, like
    /// the rest of this turn's phase bookkeeping, when the turn changes. Returns the entry id, for undo.
    int addExtraPhase(int afterPhase,
                      int startPhase,
                      int exitPhase,
                      int followedByPhase,
                      int count,
                      std::function<void()> onStart = {});
    /// Undo of addExtraPhase: removes the entry by id. False, changing nothing, once it has redirected at least once.
    bool removeExtraPhase(int id);
    /// True once the AddPhase entry @p id has redirected at least once, or no longer exists (every copy used):
    /// checkUndo()'s read-only half of removeExtraPhase().
    bool extraPhaseStarted(int id) const;
    int getExtraPhaseQueueSize() const
    {
        return extraPhaseQueue.size();
    }
    /// SKIP-PHASE: @p playerId skips the step or phase @p firstPhase..@p lastPhase as @p span says. Only entering it
    /// from an earlier phase uses a skip; a manual jump past it does not. Returns the entry id, for undo.
    int addPhaseSkip(int playerId, int firstPhase, int lastPhase, PhaseSkipSpan span);
    /// Undo of addPhaseSkip. False, changing nothing, once it has skipped something or is over.
    bool removePhaseSkip(int id);
    /// True while the skip @p id is still there and has skipped nothing: checkUndo()'s half of removePhaseSkip().
    bool phaseSkipUnused(int id) const;
    /// The skips @p playerId still has, those waiting for their next turn included.
    int getPhaseSkipCount(int playerId) const;
    bool reverseTurnOrder()
    {
        return turnOrderReversed = !turnOrderReversed;
    }

    void createGameJoinedEvent(Server_AbstractParticipant *participant, ResponseContainer &rc, bool resuming);

    GameEventContainer *
    prepareGameEvent(const ::google::protobuf::Message &gameEvent, int playerId, GameEventContext *context = nullptr);
    GameEventContext prepareGameEventContext(const ::google::protobuf::Message &gameEventContext);

    void sendGameStateToPlayers();
    void sendGameEventContainer(GameEventContainer *cont,
                                GameEventStorageItem::EventRecipients recipients = GameEventStorageItem::SendToPrivate |
                                                                                   GameEventStorageItem::SendToOthers,
                                int privatePlayerId = -1);
    void returnCardsFromPlayer(GameEventStorage &ges, Server_AbstractPlayer *player);

    /** @brief Get the current deck validation strategy (non-owning). */
    Server_DeckValidationStrategy *getDeckValidationStrategy() const
    {
        return deckValidationStrategy.data();
    }
    /** @brief Replace the deck validation strategy; takes ownership of @p strategy. */
    void setDeckValidationStrategy(Server_DeckValidationStrategy *strategy);

    bool isPrereleaseLobby() const
    {
        return prereleaseEvent;
    }
    int getPrereleaseEventId() const
    {
        return prereleaseEventId;
    }
    /** @brief Marks this game as a match of prerelease event @p eventId that only @p players may sit in. */
    void setPrereleaseMatch(int eventId, const QStringList &players);

    /** @brief The match result strategy (non-owning). */
    Server_MatchResultStrategy *getMatchResultStrategy() const
    {
        return matchResultStrategy.data();
    }
    /** @brief Replace the match result strategy; takes ownership of @p strategy. */
    void setMatchResultStrategy(Server_MatchResultStrategy *strategy);
    /** @brief The prerelease match's draw offer (cockatrice-commander#721). Refused outside a prerelease match. */
    Response::ResponseCode offerDraw(int playerId, GameEventStorage &ges);
    /** @brief Accepts the opponent's pending draw offer: the match ends as a draw and the game closes. */
    Response::ResponseCode acceptDraw(int playerId, GameEventStorage &ges);
    /** @brief Any other game action withdraws a pending draw offer. */
    void withdrawDrawOffer(GameEventStorage &ges);

    /** @brief Get the current game lifecycle strategy (non-owning). */
    Server_GameLifecycleStrategy *getLifecycleStrategy() const
    {
        return lifecycleStrategy.data();
    }
};

#endif
