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
#include "copy_origin_ptr.h"
#include "effect_duration.h"
#include "libcockatrice/protocol/pb/game_event_context.pb.h"
#include "libcockatrice/rules/trigger_spec.h"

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
// IWYU pragma: keep
// ServerInfo_Game is passed by value to the gameInfoChanged() signal, so the
// moc-generated code needs the complete type.
#include <libcockatrice/protocol/pb/serverinfo_game.pb.h>
#include <memory>
#include <optional>
#include <qtmetamacros.h>
#include <utility>

class CombatState;
class Server_CommanderParty;
class ServerJournal;
struct DepartedEventCard;
struct DepartedGrant;
struct OfferedMember;
struct PhaseSkipState;
struct SpellTargetRecord;
struct TriggerEvent;
struct TriggerEventRecord;
struct ZoneBatchCard;
class EnterPromptQueue;
class QTimer;
class GameEventContainer;
class GameReplay;
class Server_Room;
class Command_AddTestPlayer;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Player;
class PlannedEffect;
struct EffectPlanContext;
class Server_ArrowTarget;
class ServerInfo_Prompt;
class Server_AbstractParticipant;
class ServerInfo_User;
class ServerInfo_Game;
class Server_AbstractUserInterface;
class Event_GameLogNotice;
class Event_GameStateChanged;
class Server_DeckValidationStrategy;
class Server_GameLifecycleStrategy;
class Server_MatchResultStrategy;
enum class DutyMoment;
struct CombatAdvance;
struct EffectsBeforeDeaths;
struct EffectStatic;
struct TextBoxSwap;
struct EndOfTurnBuff;
#include "game_config.h"
struct GameRoleInfo;
struct LeftEffects;
struct PassedMoment;
struct PendingResolve;
struct RestartRequest;
struct KeptUndoHistory;
struct ResolveRecord;
struct ResolveSnapshotCard;
struct ResolveUndoStep;
struct SbaState;
namespace gaplog
{
class GapRecorder;
}
namespace rules
{
struct CardFacts;
struct SpellFacts;
struct TurnCounters;
struct TurnDamage;
struct TurnHistory;
} // namespace rules
namespace serverrules
{
struct DurationMoment;
class PlayPermissionBook;
} // namespace serverrules
namespace google
{
namespace protobuf
{
class Message;
} // namespace protobuf
} // namespace google

/// A card on some player's stack zone. Card ids are per player, so the pair is the identity; `batch` is not part of it.
struct StackRef
{
    int playerId = -1;
    int cardId = -1;
    quint64 batch = 0; ///< the command that put it on the stack: what one command put there is simultaneous (CR 603.3b)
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
    int action = 0; ///< a rules::TokenEffect::EndStep value: what is done (Exile/Sacrifice/Destroy) and when
    bool madeInEndStep = false; ///< made during an end step: it waits for the next one
    /// AtEOTCondition$: a rules::TokenEffect::EndStepCondition value (0 for none): the action is done only while it
    /// holds as the step begins; the duty is spent either way. SourceNotRingBearer reads the permanent that made the
    /// duty, named by (player, card, zone changes) so a copy of this struct never holds a pointer to it.
    int condition = 0;
    int conditionSourcePlayerId = -1;
    int conditionSourceCardId = -1;
    int conditionSourceZoneChanges = 0;
    QString source; ///< the name of the card that made the token, for the game state
    /// creatorId (set by addEndStepDuty when unset): the player the duty belongs to ("your"); only they can sacrifice
    /// the permanent (CR 701.21a) and a duty of a player who left the game never runs (CR 800.4a). object /
    /// zoneChanges: the same permanent as long as the pointer is alive and the count of its zone changes is unchanged
    /// (CR 400.7). The duty never holds the permanent's address: a token is deleted once it leaves, and another card
    /// can be made at that address (#4660).
    int creatorId = -1;
    int zoneChanges = 0;
    QPointer<QObject> object;
    /// Stable serial of the permanent (0: not recorded); finds the same object after undo makes a token again.
    quintptr cardSerial = 0;

    /// Names @p card as the permanent: its object, serial and zone-change count.
    void setCard(const Server_Card *card);

    /// What the duty does.
    enum class What
    {
        Exile,
        Sacrifice,
        Destroy,
        ReturnToHand,
        RemoveCounters ///< RemovePhase$ counters come off; the permanent stays
    };
    What what() const;
    /// The moment it is due: an end step (anyone's, or the creator's) or end of combat or an upkeep (anyone's, or the
    /// creator's).
    enum class When
    {
        EndStep,
        YourEndStep,
        EndOfCombat,
        YourUpkeep,
        Upkeep,
        Cleanup ///< the cleanup step: due as the turn ends, whether or not it was made in the end step
    };
    When when() const;
};

/// LAYER-2-CONTROL (CR 613.1b, 613.7): one control-changing effect on a battlefield permanent.
/// Unified across resolved GainControl spells/abilities (Resolution), Control Magic / Steal Enchantment-style
/// continuous statics (StaticAura), and manual TABLE -> TABLE drags (ManualOverride).
struct ControlEffect
{
    enum class Kind
    {
        Resolution,
        StaticAura,
        ManualOverride,
    };

    int effectId = 0; ///< unique id assigned by Server_Game::addControlEffect (for GainControl undo push/pop)
    QPointer<Server_Card> subject;
    int subjectZoneChanges = 0;
    quintptr subjectSerial = 0; ///< stable serial of the subject (0: not recorded)
    quint64 timestamp = 0;
    int controllerId = -1;
    Kind kind = Kind::Resolution;
    serverrules::Duration duration = serverrules::Duration::permanent();
    quintptr staticSourceKey = 0;
    int staticSourceZc = 0;
    bool whileSource = false;
    QString sourceName;
    bool untapOnApply = false;
    int baselineControllerId = -1;
    bool leftControlAsIs = false; ///< StaticAura whose Affected$ was unreadable; control was left unchanged
};

/// Whether @p card is the permanent @p entry is about, following its stable serial across undo.
bool controlSubjectIs(const ControlEffect &entry, const Server_Card *card);

class SnapshotRegistry;
namespace gamestate
{
struct GameStateDelta;
struct RulesAccess;
} // namespace gamestate
namespace undoentries
{
struct State;
}

class Server_Game : public QObject
{
    Q_OBJECT
    friend struct gamestate::RulesAccess; // game_state_rules.cpp: whole game and rules state capture and restore
    friend struct SimGameAccess;          // tests/sim/sim_runner reads the reconnect snapshot
public:
    /// #4682: the most players a game may be created for (the client's spin box stops there too).
    static constexpr int kMaxPlayers = 100;
    /// S2a2: the game's day/night state (CR 730). Only a `DayTime$ Neither` enter line changes it so far; it is kept
    /// for the game and taken back with the resolve that set it.
    enum class DayTime
    {
        Neither,
        Day,
        Night,
    };

    /// CR 104.3 / 704.5: why a player would lose the game. @ref SpellEffect is a LosesGame effect.
    enum class GameLossReason
    {
        LifeReachedZero,
        Poisoned,
        CommanderDamage,
        Milled,
        SpellEffect,
    };

    /// What one trip through the loss point did. Lost: the ordinary notice (or the effect handler's concede offer)
    /// applies. Shielded: a GameLoss CantHappen line stops the loss, with no notice. Replaced: a held "would lose"
    /// body ran or was planned. Unknown: an effect may replace the loss but the server can't tell or run it, so the
    /// players are told and left to decide.
    enum class LossOutcome
    {
        Lost,
        Shielded,
        Replaced,
        Unknown,
    };

    /// The result of planning a player's loss: the held body's effects (without its retire step), the Effect to use
    /// up, or the card that may replace the loss when the server can't tell.
    struct LossPlan
    {
        LossOutcome outcome = LossOutcome::Lost;
        const Server_Card *unknownCard = nullptr;
        QList<std::shared_ptr<PlannedEffect>> effects;
        std::shared_ptr<PlannedEffect> unknownNotice;
        int retireEffectId = -1;
        QList<GameLossReason> lostReasons; ///< reasons that still cause a loss when outcome is Lost
    };

    /// Records the undo steps of a resolve/combat record being built into that record for the lifetime of this
    /// scope; outside it the command's snapshot entry takes them back.
    class UndoStepsScope
    {
    public:
        UndoStepsScope(Server_Game *game, QList<ResolveUndoStep> *steps);
        ~UndoStepsScope();
        UndoStepsScope(const UndoStepsScope &) = delete;
        UndoStepsScope &operator=(const UndoStepsScope &) = delete;

    private:
        Server_Game *game;
        QList<ResolveUndoStep> *previous;
    };

    /// Keeps the loss batch open for the lifetime of the scope and ends it on every exit, including early returns.
    /// Call finish() before pushing an undo record that the held loss bodies' steps belong to.
    class LossBatchScope
    {
    public:
        LossBatchScope(Server_Game *game, GameEventStorage *ges);
        ~LossBatchScope();
        void finish();
        LossBatchScope(const LossBatchScope &) = delete;
        LossBatchScope &operator=(const LossBatchScope &) = delete;

    private:
        Server_Game *game;
        GameEventStorage *ges;
    };

public:
    /// The registry that keeps destroyed cards alive while a snapshot or delta still names them (created on first use).
    SnapshotRegistry &snapshotRegistry();
    /// The registry if one exists, else null: the delete sites ask this so a game that never snapshots pays nothing.
    [[nodiscard]] SnapshotRegistry *findSnapshotRegistry() const
    {
        return snapshotRegistryPtr;
    }
    /// UNDO-S3: the keyframes and capture scope of this game (created on first use).
    undoentries::State &undoState();

private:
    SnapshotRegistry *snapshotRegistryPtr = nullptr; ///< a child of this game, deleted with it
    undoentries::State *undoStatePtr = nullptr;      ///< keyframes and the open capture scope (undo_entries.h)
    ResolveRecord *enterWorkCollectorPtr = nullptr;  ///< the batch whose per-card enter work is being collected
    std::unique_ptr<ResolveRecord> pendingEnterWork; ///< enter work a command keeps until its record or Snapshot
    struct RulesState;
    std::unique_ptr<RulesState> rules;
    struct HeldMembers;
    std::unique_ptr<HeldMembers> held;
    ServerJournal &journal; ///< L1: this turn's gated commands (in HeldMembers)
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
    QList<int> seatHistory;                          ///< seatOrder including the seats of players who left or conceded
    QSet<QString> allPlayersEver, allSpectatorsEver; ///< real users only: test players (#2325) are never stored
    int testPlayersAdded = 0;
    int testPlayerCascade = 0; ///< #2325: >0 while an admin's test players leave with them                        ///<
                               ///< #2325: numbers the default "Test player N" names
    bool gameStarted;
    bool gameClosed;
    int gameId;
    QString description;
    QString password;
    int maxPlayers;
    QList<int> gameTypes;
    int activePlayer, activePhase;
    int resolvingControllerId = -1;  ///< EXILED-BY-YOU: whose effect is resolving now (-1 outside a resolve)
    bool resolvingTriggered = false; ///< the effect resolving now is a triggered ability's
    int replacementDepth = 0;        ///< replacement-effect bodies being planned or run (see ReplacementScope)
    int serverUntapTurn = -1;        ///< #2013: the turn whose untap step the server ran
    QSet<int> serverUntapKeptTapped; ///< #2013: ids of the active player's permanents it left tapped
    int turnNumber = 0;              ///< turns the current game has had, the current one included (0 before the first)
    /// S2a2: day or night (CR 730), set by a `DayTime$ Neither` enter line; neither before the first such card.
    DayTime dayTime = DayTime::Neither;
    /// Storied: the players who ever controlled three or more artifacts, legendaries and/or Sagas (their enduring
    /// story, kept for the rest of the game). Only meaningful while enduringStoryTracked.
    QSet<int> enduringStory;
    bool combatDamageStep = false;     ///< set while the combat damage deal runs (CombatDamage$ True shields count)
    bool enduringStoryTracked = false; ///< set at game start; a game without it answers Unknown
    int startingPlayerId = -1;         ///< S2a2: the starting player, fixed when every player has kept
    int pregameStartingPlayerId = -1;  ///< the first turn's player, kept while pregame actions may move activePlayer
    QHash<int, int> turnsTaken;        ///< S2a2: turns each player has taken (Forge `Count$YourTurns`)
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
    int destroyDepth = 0;                         ///< DestroyScope nesting (#2269)
    int destroyCauser = -1;                       ///< the innermost DestroyScope's causer player (-1 unknown)
    int resolveUndoDepth = 0;                     ///< ResolveUndoScope nesting (#3010)
    ResolveRecord *activeResolveRecord = nullptr; ///< the resolve being built, so sweepDurations can record undo steps
    /// Undo steps target while a resolve/combat record is being built (UndoStepsScope); null outside one.
    QList<ResolveUndoStep> *activeUndoSteps = nullptr;
    /// Players whose held "would lose" body is running right now, and the new reasons it causes to process once it
    /// finishes.
    QHash<const Server_Player *, QList<GameLossReason>> resolvingLossReplacement;
    /// Reasons noted while an event (combat damage, a commander hit) is being applied; the loss point runs once per
    /// player when the outermost batch ends.
    int lossBatchDepth = 0;
    QList<QPair<const Server_Player *, GameLossReason>> pendingLossReasons;
    QList<QPointer<const QObject>> *tokenFactsWaiting = nullptr; ///< the open TokenFactsBatch's tokens
    bool prereleaseEvent;                                        ///< this game is a prerelease event lobby
    bool draftEvent;             ///< this game runs a draft before it starts (Draft Commander or a regular draft event)
    quint64 draftSecret = 0;     ///< #3187: secret seed for draft offers, never sent over the wire
    bool draftComplete = false;  ///< the draft is over; the game may start
    QStringList draftSeats;      ///< once the draft starts, the seats it locked: no other player may join
    bool sealedCommander;        ///< the prerelease event is a sealed Commander event
    QString prereleaseCode;      ///< the event's resume code
    int prereleaseEventId = -1;  ///< for a prerelease match game: its event's lobby game id
    QStringList reservedPlayers; ///< when set, only these users may sit as players
    int drawOfferedBy = -1;      ///< a prerelease match: the player with a pending draw offer
    QSet<int> drawAcceptedBy;    ///< a Commander pod: players who accepted the pending draw offer
    /// Commander Party: the ruleset id from the create-game command (empty is off) and the table's state.
    QString commanderPartyRuleset;
    Server_CommanderParty &commanderParty; ///< in HeldMembers
    /// Events of the command being processed that may trigger cards; offerTriggers() turns them into trigger
    /// offers once the command is finished. Kept on Server_Game for friend class EnterBatch.
    QList<TriggerEvent> &pendingTriggerEvents; ///< in HeldMembers
    /// M1-2: offers of `Static$ True` triggers (player id, stack card id) made by the command being processed; the
    /// runner resolves each at the end of it. Cleared with the trigger events at the start of a command.
    QList<QPair<int, int>> staticOfferQueue;
    friend class EnterBatch;
    rules::TurnHistory &editTurnHistory();
    static constexpr int MAX_TURN_CAST_HISTORY = 200;
    void recordTurnHistory(const TriggerEvent &event);
    void registerTurnHooks();
    /// D4: runs the EndStepDuty entries due at @p moment, in one undoable record. @p begins: the step begins now
    /// (false: the phase was set to it once more). @p again: right after another such step (an extra end step).
    void runDuties(DutyMoment moment, bool begins = true, bool again = false);
    int dutyMomentPlayer(DutyMoment moment) const; ///< whose end step, combat or upkeep it is
    void noteMoment(PassedMoment moment);
    static constexpr int MAX_RESOLVE_HISTORY = 50; ///< records (spells, combat damage); Snapshot entries not counted
    static constexpr int MAX_UNDO_ENTRIES = 50;    ///< records and Snapshot entries together
    void runEndStepHooks();
    struct GameEndShieldResult
    {
        bool shielded = false;
        const Server_Card *unknown = nullptr;
    };
    /// One scan for the can't-lose / can't-win shields and unreadable GameLoss replacements.
    GameEndShieldResult checkGameEndShield(const Server_Player *player, const QString &reason, bool win);
    /// Runs the pending reasons of a finished loss batch through the loss point, one call per player.
    void flushPendingLossReasons(GameEventStorage &ges);
    LossOutcome resolveLossNow(Server_Player *player, const QList<GameLossReason> &reasons, GameEventStorage &ges);
    /// Offers the Phase triggers of every phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not offered
    /// yet this turn; going backward only reaches @p toPhase itself. Sends its own events, like the end-step hooks.
    void offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId);
    /// Offers the TurnBegin triggers of the turn that just began (Mode$ TurnBegin), statics included.
    void offerTurnBeginTriggers();
    /// Sends a PHASE_STOP notice for every stopped phase from @p fromPhase (exclusive) to @p toPhase (inclusive) not
    /// sent yet this turn (backward reaches only @p toPhase), to each stopper and the active player. Nothing waits.
    void notifyPhaseStops(int fromPhase, int toPhase);
    /// M1-3: the cleanup step has no Cockatrice phase; Phase$ Cleanup lines use this number.
    static constexpr int CLEANUP_PHASE = 11;
    static constexpr int MAXIMUM_HAND_SIZE = 7;
    /// Cleanup step: the Phase$ Cleanup hooks, then the hand-size check (Commander rules). True when the active
    /// player's hand is over their limit (HAND_SIZE_EXCEEDED sent): the caller holds the turn. An offered cleanup
    /// trigger is held through cleanupTriggerHold instead.
    bool runCleanupHooks(GameEventStorage &ges);
    /// The maximum hand size of @p player now (statics included); -1 when unlimited.
    int handSizeLimit(Server_Player *player);
    /// Sends HAND_SIZE_EXCEEDED (with the limit) when @p player's hand is over their limit; true when it is.
    bool announceHandSize(Server_Player *player, GameEventStorage &ges);
    /// UntapOtherPlayer statics: untaps what they name during the new active player's untap step (cards on the
    /// active player's own side untap through the player's own untap).
    void untapForOtherPlayerStatics();
    /// REPL-UNTAP: marks the active player's tapped permanents that a supported `Event$ Untap` replacement line keeps
    /// tapped as "doesn't untap" for the untap step (their untap-all skips them), and later takes the mark off again.
    void phaseInActivePlayer();
    void untapActivePlayer();

public:
    static constexpr int UPKEEP_PHASE = 1;
    static constexpr int MAIN1_PHASE = 3;
    static constexpr int MAIN2_PHASE = 9;
    static constexpr int END_PHASE = 10;
    static constexpr bool isMainPhase(int phase)
    {
        return phase == MAIN1_PHASE || phase == MAIN2_PHASE;
    }

    /// #2013: whether a player's untap-all should leave this permanent tapped because the server's own untap step just
    /// left it tapped (held, phased out or a one-shot "doesn't untap" mark). Old clients still send their untap-all
    /// after Command_NextTurn; this keeps that echo from untapping what the untap step kept tapped. It holds only for
    /// the active player, in the turn the server untapped, up to the first main phase.
    bool keptTappedByServerUntap(int playerId, const Server_Card *card) const;
    /// #2013: the first untap-all after the server's untap step has been answered; later ones untap as usual.
    void forgetServerUntapKeep(int playerId);

private:
    void holdUntapRestricted();
    void releaseUntapHolds();
    /// OPTIONAL-UNTAP: untaps the held permanent @p pending names, as the controller chose.
    void untapOptionalCard(const PendingResolve &pending, GameEventStorage &ges);
    int inactivityCounter;
    int startTimeOfThisGame, secondsElapsed;
    bool firstGameStarted;
    bool turnOrderReversed;
    /// Lets the steps @p firstPhase..@p lastPhase offer their triggers and stops again (an extra phase began).
    void forgetPhasesReached(int firstPhase, int lastPhase);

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
    /// At a turn change, with the new active player set: drops the skips that ended with the turn and starts the
    /// WholeNextTurn ones of the new active player.
    void turnOverPhaseSkips();
    /// Uses a skip of the active player when moving from @p origin to @p newPhase enters or passes a step or phase
    /// they skip. Returns the last phase of what is skipped and sets @p redirect when the move lands in it; -1 when
    /// no skip applies.
    int takePhaseSkip(int origin, int newPhase, bool *redirect = nullptr);
    /// The untap step that begins a turn is entered from no phase: uses a skip of the new active player for it, and
    /// reports whether the step is skipped (its untap-step work must not run).
    bool takeUntapStepSkip();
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
    friend class HandSizeHoldTest_ARejoiningClientIsToldTheHoldIsOn_Test;
    /// The rules part of a game state event, shared by the state broadcast and the join/reconnect snapshot: turn
    /// direction, stack order, last resolve, the pending prompt (its choices only for the responder or an omniscient
    /// recipient) and combat.
    void fillRulesGameState(Event_GameStateChanged &event,
                            const Server_AbstractParticipant *recipient,
                            bool omniscient) const;
    Event_GameStateChanged
    createGameStateChangedEvent(Server_AbstractParticipant *recipient, bool omniscient, bool withUserInfo) const;
    /// The connection address a participant's entry was joined with, or an empty string.
    static QString participantAddress(const Server_AbstractParticipant *participant);
    /// Tells @p participant, privately, how many participants share its address.
    void sendSharedAddressCount(Server_AbstractParticipant *participant);
    /// Tells everyone behind @p address except @p except their new shared-address count.
    void sendSharedAddressCountUpdates(const QString &address, Server_AbstractParticipant *except = nullptr);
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
    /// Starts a game on the seated players: fresh zones, rules state reset, replay rollover, first turn. The readiness
    /// gates stay in doStartGameIfReady. @p keep is a restart: seats stay as they are, no d20, the activator goes
    /// first, and the kept cards enter the activator's battlefield as new objects. nullptr is an ordinary start.
    void beginNewGame(const RestartRequest *keep);
    /// Asks for a restart once the current command is over: runs from the epilogue, whatever is still on the stack or
    /// asked (CR 727.1: the old game is over). The restart clears the undo history and cannot be undone.
    void requestRestart(const RestartRequest &request);
    /// Drops a request that has not run (undo of the effect that made it); does nothing once it has run.
    void cancelRestart();
    bool hasPendingRestart() const;
    /// Whether a restart is asked for that runs as soon as the current command is over.
    bool restartReady() const;
    /// Runs the pending restart when it is ready; true when it ran. Call only once a command is over (its undo scope
    /// finished and journaled), never from inside one: the restart resets the resolve history the scope diffs against.
    bool runPendingRestart(GameEventStorage &ges);

private:
    /// #2584: the test players (#2325) draw their opening hands as the game starts; a person draws their own.
    void drawTestPlayerHands();
    /// Puts the cards @p keep names into their owners' exile in the rebuilt zones, and returns them.
    QList<Server_Card *> exileKeptCards(const RestartRequest &keep);
    /// Puts @p kept onto the activator's battlefield, with their enters replacements.
    void enterKeptCards(int activatorId, const QList<Server_Card *> &kept);
    /// Resets every piece of game-wide rules state that must not outlive a game (audit in the definition).
    void resetRulesForNewGame();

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
    /// How many participants in this game share @p participant's connection address, itself included.
    /// An unset address never groups (returns 1). Read on the game thread.
    int getSharedAddressCount(const Server_AbstractParticipant *participant) const;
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
    /// Steps around the table: +1 is the next seat to the left (CR 101.4 / 103.1: turns pass to the left), -1 the
    /// seat to the right. A reversed turn order (Aeon Engine) changes whose turn is next, not where players sit.
    static constexpr int SEAT_STEP_LEFT = 1;
    static constexpr int SEAT_STEP_RIGHT = -1;
    /// Whether the seats can be read: a seat order has been set for this game.
    bool hasSeatOrder() const
    {
        return !seatOrder.isEmpty();
    }
    /// The step turns go in from one seat to the next: left, or right while the turn order is reversed.
    int turnOrderStep() const
    {
        return turnOrderReversed ? SEAT_STEP_RIGHT : SEAT_STEP_LEFT;
    }
    /// The players still in the game in seat order; a live player without a seat follows, by id, as in nextTurn().
    /// Empty when no seat order has been set.
    QList<int> liveSeatOrder() const;
    /// The players still in the game, walking the seats from @p fromId in @p step direction (SEAT_STEP_LEFT or
    /// SEAT_STEP_RIGHT), wrapping round. @p fromId is first when it is live; players who have left are skipped,
    /// though the seat history still anchors a player who just left (CR 800.4m). Empty when the seat order cannot
    /// be read or @p fromId has no seat.
    QList<int> seatsFrom(int fromId, int step) const;
    /// The next player still in the game from @p fromId in @p step direction, or -1 when the seat order cannot be
    /// read or there is nobody else at the table.
    int nextSeatFrom(int fromId, int step) const;
    int getGameId() const
    {
        return gameId;
    }
    /// #3187: a secret per-game seed mixed into draft offers so they cannot be predicted in advance.
    quint64 getDraftSecret() const
    {
        return draftSecret;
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
    /// The Forge `ValidLoseReason$` / `ValidWinReason$` word for @p reason.
    static QString gameLossReasonName(GameLossReason reason);
    /// The one loss point (CR 104.3 / 704.5): every way a player loses goes through here. Drops the loss when a
    /// `GameLoss | Layer$ CantHappen` shield for @p reason applies (no notice); runs a held "the next time you would
    /// lose the game" body if one applies, uses up its Effect and records one undo unit; reports an effect that may
    /// replace the loss when the server can't tell instead of the plain notice; otherwise sends the usual notice.
    /// The server never concedes the player for them.
    LossOutcome playerWouldLose(Server_Player *player, GameLossReason reason, GameEventStorage &ges);
    /// Applies all reasons one event gave @p player together: one held body replaces them once, and a shield only
    /// for one reason leaves the others.
    LossOutcome playerWouldLose(Server_Player *player, const QList<GameLossReason> &reasons, GameEventStorage &ges);
    /// Convenience overload taking the Forge reason word (`LifeReachedZero`, `Poisoned`, `CommanderDamage`,
    /// `Milled`, `SpellEffect`).
    LossOutcome playerWouldLose(Server_Player *player, const QString &reason, GameEventStorage &ges);
    /// Notes loss reasons while an event is applied (CR 510.2 / 704.3) and runs the loss point once per player when
    /// the outermost batch ends. Every beginLossBatch must be paired with endLossBatch.
    void beginLossBatch();
    void endLossBatch(GameEventStorage &ges);
    /// The planner half of playerWouldLose: changes nothing and sends nothing. When @p ctx is null a fresh context
    /// without answers is built, so a body that needs a question counts as one the server can't run.
    LossPlan planPlayerWouldLose(Server_Player *player, GameLossReason reason, const EffectPlanContext *ctx = nullptr);
    LossPlan planPlayerWouldLose(Server_Player *player,
                                 const QList<GameLossReason> &reasons,
                                 const EffectPlanContext *ctx = nullptr);
    /// True when a `GameLoss | Layer$ CantHappen` line shields @p player for @p reason, or with @p win a `GameWin`
    /// line stops them from winning. An empty reason only matches a shield for every reason.
    bool gameEndShielded(const Server_Player *player, const QString &reason, bool win);
    /// Commander Party state; inactive in a game without a ruleset.
    Server_CommanderParty &getCommanderParty()
    {
        return commanderParty;
    }
    const Server_CommanderParty &getCommanderParty() const
    {
        return commanderParty;
    }
    const QString &getCommanderPartyRuleset() const
    {
        return commanderPartyRuleset;
    }
    /// GAP-LOG: this game's aggregate of places automation fell back to manual (server_gap_recorder.h).
    gaplog::GapRecorder &gapRecorder() const;
    /// Debounce window (seconds) before newly recorded in-game gaps flush with `end_reason: "live"`.
    static constexpr int GAP_LIVE_FLUSH_DELAY_SECONDS = 30;
    /// Hands the aggregate to the server's gap sink. @p reason is `live`, `ended`, or `shutdown`.
    void flushGaps(const QString &reason);
    /// GAP-LOG: the per-server salt for pseudonymous player keys (empty when recording is off).
    QByteArray gapSalt() const;
    void pushResolveRecord(const ResolveRecord &record);
    /// The resolve record being built by CardEffectResolver (null outside a resolve), so a sweep that ends a
    /// temporary copy can record the undo step on that resolve.
    void setActiveResolveRecord(ResolveRecord *record);
    ResolveRecord *getActiveResolveRecord() const;
    /// One event, one undo entry: per-card enter work (copies, choices, used-up effects) joins the resolve that is
    /// running, the record the open command pushes, or the command's own Snapshot entry, never a record per card.
    void recordEnterWork(const ResolveRecord &work);
    /// Collects enter work of one enter-event batch into one record before recordEnterWork routes it.
    void setEnterWorkCollector(ResolveRecord *collector)
    {
        enterWorkCollectorPtr = collector;
    }
    ResolveRecord *enterWorkCollector() const
    {
        return enterWorkCollectorPtr;
    }
    void clearPendingEnterWork();
    /// The resolve waiting for an answer, or nullptr. Manual play is never blocked by it.
    const PendingResolve *getPendingResolve() const;
    int newPromptId();
    int promptDeadline() const;
    /// Stores @p pending and tells the table: the responder gets the options, others a stripped copy.
    void openPrompt(const PendingResolve &pending, GameEventStorage &ges);
    /// Ends the pending prompt (does nothing without one) and tells the table. @p reason is an
    /// Event_PromptClosed::Reason; a non-empty @p why also logs a RESOLVE_REFUSED notice.
    void closePrompt(int reason, const QString &why, GameEventStorage &ges);
    /// Tells the table how the question @p pending ended. @p build makes the notice from the card name and @p why it is
    /// given. When the question is about a hidden card, or @p why names one (a card in a hand, a library or a
    /// sideboard, or a face-down one), only the player who was asked, or the caster, gets that name; the others get
    /// the notice without it. Every notice about a question that ended goes through here, except a splice offer's,
    /// which only its own player gets.
    void enqueuePromptNotice(const PendingResolve &pending,
                             const QString &why,
                             const std::function<Event_GameLogNotice(const QString &, const QString &)> &build,
                             GameEventStorage &ges) const;
    /// What the reason of a refusal is about. Resolve: an effect that may have read cards in a hand or a library, so a
    /// name that also belongs to a card in a hand counts as hidden. Public: a card in play or a player's own action, so
    /// a name some public card has is public.
    enum class RefusalAbout
    {
        Public,
        Resolve
    };
    /// Tells the table that something @p actorId tried was refused. Every refusal that can name a hidden card (in a
    /// hand, a library or a sideboard, or face down) goes through here. The actor gets @p notice as it is, unless its
    /// reason names a card only another player knows. The others get it without the hidden name: "a card", no
    /// hand card id and no reason when @p source, the card it is about, is hidden, and a neutral reason when only the
    /// reason names one. Without a @p source, a card name in a Public refusal counts as hidden when only hidden cards
    /// have it.
    /// @p nameForOthers, when given, is the card name they get instead (a face-down spell).
    void enqueueRefusal(const Event_GameLogNotice &notice,
                        int actorId,
                        const Server_Card *source,
                        GameEventStorage &ges,
                        RefusalAbout about = RefusalAbout::Public,
                        const QString &nameForOthers = {}) const;
    /// Cancels the pending prompt when @p playerId is its caster or responder (left or conceded).
    void cancelPromptFor(int playerId, GameEventStorage &ges);
    /// SPLICE: the open splice offers (which cards from hand to splice onto a spell being cast). Only the caster, and
    /// whoever sees their private events, is told of one: it is not the pending resolve and it blocks nobody else.
    const PendingResolve *spliceOfferById(int promptId) const;
    const PendingResolve *spliceOfferFor(int casterId, int cardId) const;
    void openSpliceOffer(PendingResolve offer, GameEventStorage &ges);
    /// @p reason is an Event_PromptClosed::Reason; a non-empty @p why also logs a notice, for the caster only.
    void closeSpliceOffer(int promptId, int reason, const QString &why, GameEventStorage &ges);
    /// At the end of a command: drops the offers whose spell has left the stack, tells the casters what an undo took
    /// back or restored, and sends an offer again that another question had hidden.
    void syncSpliceOffers(GameEventStorage &ges);
    void fillPrompt(ServerInfo_Prompt *out, const PendingResolve &pending, bool withOptions) const;
    CombatState &getCombat();
    const CombatState &getCombat() const;
    /// How many resolve records were ever pushed; a command that grew it made the last record.
    QHash<QString, int> &getStateTriggerLatches();
    /// Offers every state trigger whose condition holds and that has no instance pending.
    void offerStateTriggers(GameEventStorage &ges);
    int getResolvesRecorded() const;
    /// Adds stack offers (player id, stack card id) made right after a resolve to its record, so undo withdraws them.
    void addOffersToLastResolve(const QList<QPair<int, int>> &offers);
    /// M1-2: joins what a resolve recorded (steps, offers, resolve-limit uses, city's blessing) to the last record, so
    /// one undo takes back both. Does nothing when there is no record.
    void joinToLastResolve(const ResolveRecord &extra);
    /// M1-2: queues the offer of a `Static$ True` trigger for runStaticOffers.
    void queueStaticOffer(int playerId, int cardId);
    /// M1-2: resolves the queued `Static$ True` offers with no stack and no questions (at most 8 passes), at the end
    /// of a command. A resolve that needs an answer or is refused leaves its offer as an ordinary one. @p joinCause:
    /// the command made a spell or ability resolve record, which the static steps join; otherwise they get a record of
    /// their own (noSpell). Offers made outside a command pass false.
    void runStaticOffers(GameEventStorage &ges, bool joinCause);
    /// The number of the last resolve record; undoing it gives the number back.
    int getResolveDepth() const;
    /// The number of the record the command being processed made, 0 when it made none.
    int getCommandResolveDepth() const;
    /// Adds offers and undo steps to record @p number (getResolveDepth), if it is still in the history.
    /// Whether that record was there: a concession clears the history.
    bool addToResolve(int number, const QList<QPair<int, int>> &offers, const QList<ResolveUndoStep> &steps);
    /// A record (spell, combat damage) is in the history. Snapshot entries are not counted: the callers that look at
    /// "the last record" mean the last resolve, whatever commands came after it.
    bool hasResolveHistory() const;
    const ResolveRecord &lastResolveRecord() const;
    /// UNDO-S3: pushes a Snapshot entry holding the reverse @p delta of one command (or server action) by @p actorId.
    /// Evicts the oldest entries beyond MAX_UNDO_ENTRIES and releases what they pinned.
    /// @p step marks a server step entry (a rewind point at the start of a step): it does not count toward the cap.
    void pushSnapshotEntry(int actorId,
                           const QString &label,
                           std::shared_ptr<const gamestate::GameStateDelta> delta,
                           bool step = false,
                           bool nameHidden = false,
                           const QString &cardName = QString(),
                           const QString &cardProviderId = QString());
    /// Replaces the newest Snapshot entry's delta (a later segment of the same chain joined it).
    void replaceLastSnapshotDelta(std::shared_ptr<const gamestate::GameStateDelta> delta);
    /// Replaces the delta of the history entry with @p id, if it is still there (a record with hand-written steps
    /// gets its command's final reverse delta when the command ends).
    void replaceResolveDelta(int id, std::shared_ptr<const gamestate::GameStateDelta> delta);
    /// UNDO-S5: a rewind applied a Snapshot entry; the command's end sends every participant one full game state.
    void markRewindResync()
    {
        rewindResyncPending = true;
    }
    /// UNDO-S5: sends the events @p ges holds so far, then (once) the full state as Event_GameStateChanged, so a
    /// client's final state after a rewind is the resync. Does nothing unless markRewindResync was called.
    void flushRewindResync(GameEventStorage &ges);
    /// The newest entry of any kind (what Command_UndoResolve takes back), if there is one.
    bool hasUndoEntries() const;
    const ResolveRecord &lastUndoEntry() const;
    /// The id the next pushed entry gets (a keyframe remembers it).
    int nextUndoEntryId() const;
    /// QOL-UNDO-TO-POINT: how many records are in the history, and which one has @p id (-1: none; folded members
    /// have no id of their own).
    int resolveRecordCount() const;
    int findResolveRecord(int id) const;
    const ResolveRecord &resolveRecordAt(int index) const;
    void popResolveRecord();
    /// popResolveRecord for a rewind that may still be put back: the entry keeps its cards alive until it goes to
    /// releaseTakenRecords or putBackUndoHistory puts it back. There must be one.
    ResolveRecord takeResolveRecord();
    void releaseTakenRecords(const QList<ResolveRecord> &taken);
    /// What an undo changes and a GameStateSnapshot leaves out: the entries (making a token again renames it in the
    /// older ones), what came back as what, and the effect lines the clients got last.
    [[nodiscard]] std::shared_ptr<const KeptUndoHistory> keepUndoHistory() const;
    /// No entry may have been released since.
    void putBackUndoHistory(const KeptUndoHistory &kept);
    /// G1b: folds the last @p count records into one (the earlier ones become members of the newest) so one undo takes
    /// them all back.
    void foldResolveRecords(int count);
    void stackCardAdded(int playerId, int cardId);
    void stackCardRemoved(int playerId, int cardId);
    /// Drops every entry of one player (their stack zone was emptied or destroyed).
    void stackPurgePlayer(int playerId);
    /// An undo's restore: moves the entry to index (clamped) with the batch it left with; no effect if the card is
    /// not on a stack or index < 0.
    void setStackSlot(int playerId, int cardId, int index);
    /// Renames an entry in place when an undo gives a card back its old id after it returned to the stack.
    void renameStackCard(int playerId, int oldCardId, int newCardId);
    /// Slot of a card in the global order, bottom to top, or -1.
    int globalStackIndexOf(int playerId, int cardId) const;
    const QList<StackRef> &getStackOrder() const;
    /// OPPONENT-RESOLVES: per entry of the stack order, the opponent who may resolve it too (-1: none), see
    /// serverrules::opponentWhoMayResolve.
    [[nodiscard]] QList<int> stackResolvers() const;
    /// Emits one Event_StackChanged into ges if the order, or who may resolve an entry, changed since the last flush.
    void flushRulesState(GameEventStorage &ges);
    /// Same, for changes outside a command: sends straight to the game.
    void flushRulesState();
    /// QOL-UNDO-TO-POINT: the resolve list differs from what the last flush sent.
    bool resolveHistoryChanged() const;
    void trimResolveHistory();
    void releaseEntry(const ResolveRecord &entry);
    void clearResolveHistory();
    /// EVENT-CARD-AMOUNTS: fills @p event.facts with the subject card's last-known facts (as it is now, at event time)
    /// when the mode reads them (TriggeredCard$CardPower) and the event did not already carry them. Face-down cards,
    /// ZoneChanged moves of hidden cards and cards without a script stay blank.
    void captureEventCardFacts(TriggerEvent &event) const;
    /// Automated card effects: remembers an event of the command being processed.
    /// MODES-AT-CAST: a spell was cast (put on a stack from hand or command zone) in the command being processed.
    void noteCastForChoice(int playerId, int cardId);
    /// MODES-AT-CAST: asks each spell cast by this command for its cast-time choices; call once the command is done.
    void openCastChoices(GameEventStorage &ges);
    void noteTriggerEvent(const TriggerEvent &event);
    /// What happened this turn (rules/turn_history.h): kept only while card effects are automated, cleared when a turn
    /// begins. Shared and never changed in place once handed out, so a copy of the pointer is a snapshot.
    std::shared_ptr<const rules::TurnHistory> getTurnHistory() const;
    /// An activated ability taken back off the stack was not activated: drop its record from this turn's history.
    void forgetActivation(const QObject *token);
    /// Tells the turn's history how often a cast spell was kicked, known once it is paid (-1: not known any more).
    void noteCastKicks(int casterId, const Server_Card *spell, int timesKicked);
    /// PLAY-PERMISSION: stored play grants, and the count of lands @p playerId has played this turn (in TurnHistory, so
    /// it resets with the turn). noteLandPlayed returns the new count; it counts nothing with automation off.
    serverrules::PlayPermissionBook &getPlayBook();
    int noteLandPlayed(int playerId);
    /// Takes back the latest land play noted for @p playerId this turn (a permitted land play taken back).
    void forgetLandPlayed(int playerId);
    /// DAMAGED-BY: remembers for the rest of the turn that @p source damaged @p victim.
    void noteDamagedBy(QPair<quintptr, int> victim, QPair<quintptr, int> source);
    /// Tallies a DamageDone event for the turn-history damage counts.
    void noteDamageTally(const TriggerEvent &event);
    void notePlayerDamage(int playerId, int amount, bool combat);
    /// Mode$ DamagePreventedOnce: @p amount damage that would have been dealt to @p playerId was prevented (no event
    /// for 0).
    void notePlayerDamagePrevented(int playerId, int amount);
    void noteCountersAdded(const rules::TurnCounters &counters);
    /// The player whose spell or ability is resolving puts its counters; -1: the permanent's controller does.
    int setCounterActor(int playerId);
    /// Remembers for the rest of the turn the noncombat damage a source dealt (`Count$NonCombatDamageThisTurn`).
    void noteNonCombatDamage(const rules::TurnDamage &damage);
    /// ATTACKED-BY-SOURCE: remembers (or, undeclaring, forgets) for the rest of the turn that @p source declared an
    /// attack against @p playerId (`Target$ Player.attackedBySourceThisTurn`), and tracks per-player distinct
    /// opponents attacked this turn when @p attackerPlayerId >= 0. @p playerItself: the attack is on the player, not on
    /// a permanent of theirs. Returns whether undeclaring forgot such a direct attack.
    bool noteAttackedPlayer(QPair<quintptr, int> source,
                            int playerId,
                            bool attacked,
                            int attackerPlayerId = -1,
                            bool playerItself = true);
    /// REGEN-THIS-TURN: tallies a use of a regeneration shield on @p source (identity and zone-change count) for the
    /// `Count$RegeneratedThisTurn` amount.
    void noteRegenerated(QPair<quintptr, int> source);
    /// BLOCKED-THIS-TURN: records the current combat's blockers in the turn history when @p locked, or drops them when
    /// the blocks are unconfirmed. The record outlives the combat so `blockedThisTurn` stays readable in later phases.
    void noteBlocksLocked(bool locked);
    /// An effect changed who blocks whom after the blocks were locked: records the new blocks and returns what was
    /// added, for forgetEffectBlocks() to take back on undo.
    std::shared_ptr<const rules::TurnHistory> noteEffectBlocks();
    void forgetEffectBlocks(const rules::TurnHistory &added);
    /// Remembers the attacker of a confirmed declaration (an Attacks event) for the rest of the turn, once per combat
    /// (`Count$AttackersDeclared`, `Count$CreaturesAttackedThisTurn`). It stays when the creature leaves.
    void noteAttackDeclared(const TriggerEvent &event);
    /// ATTACKED-THIS-COMBAT: the current combat's attackers were unconfirmed, so their declaration count starts over
    /// (a re-confirm offers the Attacks events again). The turn forgets those still attacking; one that left the
    /// combat since can't be declared again and did attack.
    void forgetDeclaredAttackers();
    /// ATTACKED-THIS-COMBAT: sets the current combat's declared-attacker count from the confirmed combat state (a
    /// re-confirm replaces it, it never adds).
    void noteAttackersConfirmed(int count);
    int getTurnHistoryEpoch() const;
    /// A permanent turned face down again (a Morph payment undone) was not turned face up this turn after all.
    void forgetTurnedFaceUp(const Server_Card *card);
    /// The number of the last combat that began, counted over the whole game. Unlike TurnHistory::combatsBegun it stays
    /// when an undo of a resolve or of mana puts the turn history back; only going back to a whole earlier state of the
    /// game takes it back.
    int getCombatSerial() const;
    /// EXILED-BY-YOU: the controller of the effect being resolved right now, -1 outside a resolve. A card moved into
    /// exile meanwhile is recorded as exiled by that player.
    int getResolvingControllerId() const
    {
        return resolvingControllerId;
    }
    void setResolvingControllerId(int playerId)
    {
        resolvingControllerId = playerId;
    }
    /// CantSacrifice / CantExile `ValidCause$ Triggered.YouCtrl`: true while a triggered ability's effect resolves.
    /// False inside a replacement effect's body (CR 614.1: a replacement effect is not a triggered ability, so what
    /// it sacrifices or exiles is not caused by the trigger that happened to be resolving).
    bool isResolvingTriggered() const
    {
        return resolvingTriggered && replacementDepth == 0;
    }
    /// Marks a replacement effect's body being planned or run, for the life of the object.
    class ReplacementScope
    {
    public:
        explicit ReplacementScope(Server_Game *_game) : game(_game)
        {
            if (game) {
                ++game->replacementDepth;
            }
        }
        ~ReplacementScope()
        {
            if (game) {
                --game->replacementDepth;
            }
        }
        ReplacementScope(const ReplacementScope &) = delete;
        ReplacementScope &operator=(const ReplacementScope &) = delete;

    private:
        Server_Game *game;
    };
    void setResolvingTriggered(bool triggered)
    {
        resolvingTriggered = triggered;
    }
    /// L1: this turn's command journal and the state of a shortcut run (server_journal.h, server_shortcut.h).
    ServerJournal &getJournal()
    {
        return journal;
    }
    const ServerJournal &getJournal() const
    {
        return journal;
    }
    /// Restores @p snapshot when it belongs to the current turn (used by mana-sacrifice undo).
    void restoreTurnHistory(const std::shared_ptr<const rules::TurnHistory> &snapshot, int epoch);
    /// A command is about to run: remembers the history so a resolve it records can give it back on undo.
    void markCommandStart();
    /// Cards @p playerId drew (any path); the undo of a draw takes them back with @p undo.
    /// Life @p playerId gained where no LifeGained event is noted (an effect's gain); the history counts it.
    void noteLifeGained(int playerId, int amount);
    void noteCardsDrawn(int playerId, int count, bool undo = false);
    /// J5d: @p card was drawn this turn (@p undo: the draw was taken back). Read by the `DrawnThisTurn` selector.
    void noteCardDrawn(const QObject *card, bool undo = false);
    /// Automated sacrifice of a permanent by @p playerId (with last-known @p facts and @p ownerId).
    void noteSacrificed(int playerId, int ownerId, const rules::CardFacts &facts, const Server_Card *card);
    /// THIS-TURN-ENTERED: @p card entered its zone this turn, from zone @p from (empty: from no zone, as a token).
    void noteCardEntered(const QObject *card, const QString &from);
    /// Drops the end-step duties of @p card (a permanent that left the battlefield is a new object if it returns).
    void forgetEndStepDutiesOf(const Server_Card *card);
    /// A token was created in @p zoneName for @p playerId: a turn-history entry from no zone (`ThisTurnEntered_*`).
    void noteTokenCreated(const Server_Card *card, const QString &zoneName, int playerId);
    /// While one is alive, noteTokenCreated notes the tokens without their facts; they are filled in once for all of
    /// them when it ends, on the board that has them all (tokens made together enter at the same time). Nothing may
    /// read this turn's history while it is alive.
    class TokenFactsBatch
    {
    public:
        explicit TokenFactsBatch(Server_Game *game);
        ~TokenFactsBatch();
        TokenFactsBatch(const TokenFactsBatch &) = delete;
        TokenFactsBatch &operator=(const TokenFactsBatch &) = delete;

    private:
        Server_Game *game;
        QList<QPointer<const QObject>> tokens;
        QList<QPointer<const QObject>> *outer;
    };
    /// Automated card effects: records a spell cast by @p playerId this turn and returns the snapshot up to and
    /// including this cast (used by `ActivatorThisTurnCast$` triggers). Bounded per player per turn.
    QList<rules::SpellFacts> recordSpellCast(int playerId, const rules::SpellFacts &spell);
    /// CAST-OTHERS: the (player, card id) trigger offers the cast of spell @p spellCardId by @p casterId made; forgets
    /// them.
    QList<QPair<int, int>> takeCastOffers(int casterId, int spellCardId);
    /// CAST-OTHERS: removes the newest cast from this turn's history when it is @p playerId's; false when it is not
    /// (a later cast came after it, or the history dropped entries), changing nothing.
    bool forgetLastCast(int playerId);
    /// How many spells @p playerId has cast this game (`Count$YouCastThisGame`).
    int spellsCastThisGame(int playerId) const;
    /// Werewolf conditions, read at an upkeep: no spell was cast last turn / some player cast two or more.
    bool noSpellsCastLastTurn() const;
    bool aPlayerCastTwoSpellsLastTurn() const;
    /// G1b: events this command has recorded that will become trigger offers once it finishes.
    bool hasPendingTriggerEvents() const;
    void clearTriggerEvents();
    /// Hands over the events of the command being processed noted so far (for a command that offers some of them
    /// itself, such as confirming attackers) and forgets them.
    QList<TriggerEvent> takeTriggerEvents();
    /// Puts back events taken with takeTriggerEvents, which the turn history has already counted.
    void setTriggerEvents(const QList<TriggerEvent> &events);
    /// A Read ahead Saga resolved its chapter choice during this command: chapters before @p firstChapter (0-based)
    /// are skipped, not offered, when its lore counters go up. Forgotten when the next command starts.
    void noteSagaReadAhead(const QObject *saga, int firstChapter);
    int sagaReadAheadOf(const QObject *saga) const;
    void clearSagaReadAhead();
    /// A SagaLoreWatch has taken its snapshot and not yet offered: lore counters added now get their chapters
    /// offered by it, so whoever adds them must not offer those chapters a second time.
    void setSagaLoreWatchOpen(bool open);
    bool getSagaLoreWatchOpen() const;
    /// Remembers @p card, which just entered its mover's battlefield from another zone.
    /// A target was chosen for @p spell (an arrow from it to @p target, @p priorTargets already chosen): the point at
    /// which "whenever you cast a spell that targets ..." (TargetsValid$) triggers are judged and offered.
    void
    noteSpellTargeted(Server_Card *spell, Server_ArrowTarget *target, const QList<Server_ArrowTarget *> &priorTargets);
    /// A spell's cost was just paid (CostPayer): offers the SpellCast triggers whose `ValidSA$` reads what was spent
    /// (`Spell.ManaSpent GE4`, `Spell.Kicked`), now that it is known.
    void noteSpellCostPaid(Server_Card *spell, GameEventStorage *freeCast = nullptr);
    void noteEntered(QObject *card);
    /// True when @p card entered via a manual move already tapped on arrival (not by an automated card effect).
    bool wasManuallyTappedOnMove(const QObject *card, int zoneChanges) const;
    /// TRIGGER-MODES-4: a Room on a battlefield showing a door that was still locked has that door unlocked (recorded
    /// on the card) and a DoorUnlocked event is noted. Does nothing off the battlefield, for a card that is not a Room
    /// split card, for a showing half that is unknown or already unlocked, or with card effects not automated.
    void noteDoorUnlocked(QObject *card);
    /// TRIGGER-MODES-5: a double-faced permanent on a battlefield now shows a different face than @p oldFace (its
    /// AttrActiveFace as it was, empty for the front). Notes a Transformed event. Does nothing for a face-down
    /// permanent, a token or copy, a card that is not a two-faced transforming card (a Room or split card), an
    /// unchanged face, or with card effects not automated.
    /// #4783: what the new face says happens as it transforms is planned by the effect itself (TransformBy::Effect);
    /// for every other cause it waits in the EnterPromptQueue, and the event is noted once it has happened.
    enum class TransformBy
    {
        Effect, ///< a resolve that planned the face's own lines with the turn (effecthandlers::planTransformLines)
        Rules,  ///< day and night, a door
        Hand,   ///< a player turned the card over
    };
    void noteTransformed(QObject *card, const QString &oldFace, TransformBy cause);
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
    /// @p causeControllerId controls the spell or ability that made the discard, when known (ValidCause$).
    void noteDiscard(QObject *card, int playerId, int causeControllerId = -1);
    /// Remembers that @p card, a Server_Card still on @p controllerId's battlefield, is about to be sacrificed by an
    /// effect or a mana ability's cost. Call before the move, while it is still what it was. Nothing when automation is
    /// off.
    void noteSacrificed(QObject *card, int controllerId);
    /// #2269: while one is alive, a card moved from a battlefield is destroyed (a Destroy effect, or lethal damage or
    /// deathtouch, CR 701.8 and 704.5g-h), so its Dies event is marked for Mode$ Destroyed. Sacrifice, zero toughness
    /// and the legend rule move cards outside one.
    class DestroyScope
    {
    public:
        /// @p causerId: the controller of the spell or ability destroying the cards, -1 when not known.
        explicit DestroyScope(Server_Game *game, bool active = true, int causerId = -1)
            : game(active ? game : nullptr), savedCauser(game ? game->destroyCauser : -1)
        {
            if (this->game) {
                ++this->game->destroyDepth;
                this->game->destroyCauser = causerId;
            }
        }
        ~DestroyScope()
        {
            if (game) {
                --game->destroyDepth;
                game->destroyCauser = savedCauser;
            }
        }
        DestroyScope(const DestroyScope &) = delete;
        DestroyScope &operator=(const DestroyScope &) = delete;

    private:
        Server_Game *game;
        int savedCauser;
    };
    /// The player whose spell or ability the live DestroyScope destroys for; -1 when none or not known.
    int getDestroyCauser() const
    {
        return destroyDepth > 0 ? destroyCauser : -1;
    }
    /// Whether a DestroyScope is alive: the cards being moved now are destroyed.
    bool isDestroying() const
    {
        return destroyDepth > 0;
    }
    /// #3010: while one is alive, cards are being moved to take a resolve back, so a permanent returning to the stack
    /// is the spell it was, not a new object.
    class ResolveUndoScope
    {
    public:
        explicit ResolveUndoScope(Server_Game *game) : game(game)
        {
            ++game->resolveUndoDepth;
        }
        ~ResolveUndoScope()
        {
            --game->resolveUndoDepth;
        }
        ResolveUndoScope(const ResolveUndoScope &) = delete;
        ResolveUndoScope &operator=(const ResolveUndoScope &) = delete;

    private:
        Server_Game *game;
    };
    /// Whether a ResolveUndoScope is alive.
    bool isUndoingResolve() const
    {
        return resolveUndoDepth > 0;
    }
    /// Remembers that @p card was tapped for mana by @p playerId, adding the letters @p produced. Nothing when
    /// automation is off.
    /// @p nonManaAbility: a stack-resolved Mana effect of a non-mana ability added it (ManaAdded `!ManaAbility`); the
    /// event's letters then end with '*'.
    void noteTappedForMana(QObject *card, int playerId, const QString &produced, bool nonManaAbility = false);
    /// Remembers that the player @p playerId became the target of a spell or ability @p sourceCard on a stack that
    /// @p sourceControllerId controls (BecomesTarget with `ValidTarget$ You`). Nothing when automation is off.
    void noteTargetedPlayer(int playerId, int sourceControllerId, QObject *sourceCard);
    /// Remembers an event that happened to a player (drew a card, gained or lost life). Nothing when automation is off.
    /// @p firstCardInDrawStep: Drawn events, 1 for the first card the player drew in the draw step, 0 for another,
    /// -1 when not a draw in the draw step.
    void notePlayerEvent(rules::TriggerSpec::Event kind,
                         int playerId,
                         int amount = -1,
                         int firstCardInDrawStep = -1,
                         int scryBottom = -1);
    /// ValidCause$ of a LifeLost event: the controller of the LoseLife spell or ability now resolving, -1 when none.
    /// Set only for the span of that effect (see LifeLossCauseScope).
    int lifeLossCauseController = -1;
    /// Names @p causeId as the controller of the spell or ability whose life loss runs in this scope (-1: none), and
    /// puts the earlier value back on exit, so nothing stays set after the effect.
    class LifeLossCauseScope
    {
    public:
        LifeLossCauseScope(Server_Game *_game, int causeId) : game(_game)
        {
            if (game) {
                saved = game->lifeLossCauseController;
                game->lifeLossCauseController = causeId;
            }
        }
        ~LifeLossCauseScope()
        {
            if (game) {
                game->lifeLossCauseController = saved;
            }
        }
        LifeLossCauseScope(const LifeLossCauseScope &) = delete;
        LifeLossCauseScope &operator=(const LifeLossCauseScope &) = delete;

    private:
        Server_Game *game;
        int saved = -1;
    };
    /// Notes counters of @p counterType (the server's name, "energy") put on player @p playerId: CounterAddedOnce
    /// for a player. Nothing when automation is off or @p amount is not positive.
    void notePlayerCounterEvent(int playerId, const QString &counterType, int amount);
    /// Notes @p change counters of @p kind removed from (positive) or put back on (negative) player @p playerId this
    /// turn, for `Count$CountersRemovedThisTurn`. Nothing when automation is off.
    void notePlayerCountersRemoved(int playerId, const QString &kind, int change);
    /// Notes a permanent changing controller (Mode$ ChangesController); @p originalControllerId controlled it before.
    void noteControllerChanged(QObject *card, int originalControllerId);
    /// Notes day becoming night or night becoming day (Mode$ DayTimeChanges).
    void noteDayTimeChanged(DayTime before, DayTime after, int controllerId);
    /// Notes the players finishing a vote (Mode$ Vote): @p voters and @p choices are parallel, each voter's id and the
    /// key of what they voted for (a Choices$ SVar, a card, a player), in voting order.
    void noteVoteFinished(const QList<int> &voters, const QStringList &choices);
    /// CR 730: sets day or night when @p after differs from it, notes the change, and shows every Daybound or
    /// Nightbound permanent the face its keyword asks for. The attribute events go to @p ges.
    void setDayTimeAndTransform(DayTime after, int controllerId, GameEventStorage &ges);
    /// The one path for a resolve changing day or night: sets it, notes DayTimeChanges, shows the Daybound/Nightbound
    /// faces when @p transform, and records a ResolveUndoStep::DayTime in @p undoSteps (the active undo target when
    /// null). False when nothing changed.
    bool changeDayTime(DayTime after,
                       int controllerId,
                       GameEventStorage &ges,
                       QList<ResolveUndoStep> *undoSteps = nullptr,
                       bool transform = true);
    /// CR 702.145: shows every Daybound/Nightbound permanent on a battlefield the face for the current day/night
    /// state, recording each change in @p ges. @p noteEvents fires Transformed for each change (false on undo).
    void showDayNightBoundFaces(GameEventStorage &ges, bool noteEvents = true);
    /// CR 700.14: records @p amount mana spent by @p playerId to cast a spell this turn and notes ManaExpend.
    void noteManaSpentToCastSpell(int playerId, int amount);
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
    EnterPromptQueue &getEnterPrompts();
    /// EnterPromptQueue::advance: finishes the entry of each card whose question is settled, then asks the next one
    /// once no prompt is open.
    void openDeferredEnterPrompt(GameEventStorage &ges);
    /// Opens the next miracle offer a draw left waiting (a draw during a resolve can't interrupt it), in turn order.
    void openDeferredMiraclePrompt(GameEventStorage &ges);
    /// OPTIONAL-UNTAP: asks the active player about the next held permanent that may stay tapped (one at a time).
    void askOptionalUntaps(GameEventStorage &ges);
    /// KW-OPENING-HAND: once, when every player has kept, queues each card in an opening hand with
    /// MayEffectFromOpeningHand and asks the owners in turn order from the fixed starting player.
    void offerOpeningHandEffects(GameEventStorage &ges);
    /// KW-OPENING-HAND: whether every seated, non-conceded player has kept.
    bool allPlayersKept() const;
    /// KW-OPENING-HAND: opens one question for all queued cards of the next player. The others don't see which cards or
    /// how many.
    void askOpeningHand(GameEventStorage &ges);
    /// KW-OPENING-HAND: asks @p owner which card of the hand to exile (Gemstone Caverns' form); no cancel.
    void openOpeningHandExile(Server_Player *owner, Server_CardZone *hand, GameEventStorage &ges);
    /// KW-OPENING-HAND: exiles the hand card @p key of @p ownerId.
    void exileFromOpeningHand(int ownerId, const QString &key, GameEventStorage &ges);
    /// KW-OPENING-HAND: applies the answer (pending.openingHand): the chosen cards go onto the battlefield.
    Response::ResponseCode
    answerOpeningHand(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// OPTIONAL-UNTAP: applies the answer to an optional-untap prompt (pending.optionalUntap).
    Response::ResponseCode
    answerOptionalUntap(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// Applies the player's answer to a "pay N life or enter tapped" replacement prompt (pending.enterTapUnlessLife),
    /// or to a "reveal a card from your hand or enter tapped" one (pending.enterTapUnlessReveal, SNARL).
    Response::ResponseCode
    answerEnterTapUnlessLife(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// Takes the Entered event of @p card out of the command being processed, so its enters triggers wait; none when it
    /// did not enter. The cards that entered together are still each other's batch afterwards.
    std::optional<TriggerEvent> takeEnteredEvent(const QObject *card);
    /// A Resolve put a permanent spell onto the battlefield: the command handler then applies its enters
    /// replacements and offers its enters triggers, as it does after a move by hand. Cleared by takeResolveEntered().
    void noteResolveEntered();
    bool takeResolveEntered();
    /// Puts a token on the controller's stack for each supported self-enters or self-dies trigger of the
    /// remembered events, then forgets them. Nothing runs until the controller resolves the token.
    void offerTriggers(GameEventStorage &ges, QList<QPair<int, int>> *created = nullptr);
    /// Remembers a ChangesZoneAll batch. Cards one command moves from and to the same zone names in several calls
    /// (an effect moving a graveyard one card at a time) are one batch.
    void noteZoneBatch(const TriggerEvent &batch);
    /// The same for a created token, which no move brings: @p entered is its Entered event. All tokens one command
    /// makes are one batch ("whenever one or more tokens enter").
    void noteTokenBatch(const TriggerEvent &entered);
    /// Marks the pending ChangesZoneAll batch of @p card leaving @p originZone as a land play: `ValidCause$
    /// LandAbility` and its `InvertValidCause$` negation read it on the batch's facts (Server_Play_Permissions knows a
    /// play once the move is done).
    void markLandPlayBatch(QObject *card, const QString &originZone);
    /// Offers the automated-command events (ChangesZoneAll, ZoneChanged, Discarded, Cycled, LifeLost, Untaps, a
    /// created token entering) and forgets every other event. Appends created (playerId, cardId) offers to
    /// @p createdOut when provided.
    void offerZoneBatches(GameEventStorage &ges, QList<QPair<int, int>> *createdOut = nullptr);
    /// Offers only the pending SpellCast triggers of @p cardId's cast, leaving the other events for the command, and
    /// returns the offers made. A free cast inside a resolve notes them like any other cast, but the prompt answer
    /// that completes the resolve offers only the automated-command events; the effect that made the cast raises
    /// them with this and keeps the offers for its undo.
    QList<QPair<int, int>> offerCastTriggers(GameEventStorage &ges, int cardId);
    bool isTurnOrderReversed() const
    {
        return turnOrderReversed;
    }
    /// Commander rules: designation is a Command_SetDesignation::Designation value.
    int getDesignationHolder(int designation) const;
    void setDesignationHolder(int designation, int playerId, GameEventStorage &ges);
    /// The one path for a designation a resolve gives (monarch, initiative, city's blessing): sets it, sends the
    /// property change, and records a ResolveUndoStep::Designation in @p undoSteps (the active undo target when null;
    /// nothing is recorded outside a resolve, the command's snapshot entry takes it back). False when @p playerId
    /// already holds it, in which case nothing changed and nothing was recorded.
    bool
    grantDesignation(int designation, int playerId, GameEventStorage &ges, QList<ResolveUndoStep> *undoSteps = nullptr);
    /// Puts back what a Designation step recorded (previous holder, or the city's blessing taken off again).
    void revertDesignation(const ResolveUndoStep &step, GameEventStorage &ges);
    /// Appends @p step to the undo target of the resolve being built; false (nothing kept) outside one.
    bool recordUndoStep(const ResolveUndoStep &step);
    /// CR 702.131: non-exclusive per-player city's blessing designation.
    bool hasCitysBlessing(int playerId) const;
    QSet<int> getCitysBlessingHolders() const;
    void setCitysBlessing(int playerId, bool has, GameEventStorage &ges);
    void clearAllCitysBlessing(GameEventStorage &ges);
    /// `IgnoreEffectCost$` (CR 116.2): whether @p playerId paid to ignore the statics of @p source this turn.
    bool ignoresEffect(int playerId, const Server_Card *source) const;
    void ignoreEffect(int playerId, const Server_Card *source);
    /// The ignore let the player do the forbidden thing, so the payment can no longer be taken back.
    void noteIgnoredEffectUsed(int playerId, const Server_Card *source);
    /// Takes back an unused ignore; false when there is none.
    bool undoIgnoredEffect(int playerId, const Server_Card *source);
    bool ignoredEffectUnused(int playerId, const Server_Card *source) const;
    /// Bookkeeping notes: the players noted under @p name (`Player.NotedFor<name>`), noting one, clearing a name.
    QSet<int> notedPlayers(const QString &name) const;
    /// Every name with its noted players, for the card facts a `NotedFor<name>` selector reads.
    QHash<QString, QSet<int>> allNotedPlayers() const;
    void notePlayer(const QString &name, int playerId);
    void clearNotedPlayers(const QString &name);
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

    /// #2325: may @p caller add or remove test players? The server must allow them ([game] allow_test_players), and
    /// the caller must be a seated admin, not a test player itself, and not acting through a judge-forced command.
    bool testPlayerCommandAllowed(const Server_AbstractParticipant *caller, const GameEventStorage &ges) const;
    /// #2325: seats a test player controlled by @p controller with one of the controller's saved decks.
    Response::ResponseCode addTestPlayer(Server_AbstractParticipant *controller,
                                         const Command_AddTestPlayer &cmd,
                                         ResponseContainer &rc,
                                         GameEventStorage &ges);
    /// #2325: removes the test player @p playerId that @p controller controls, before the game starts.
    Response::ResponseCode
    removeTestPlayer(Server_AbstractParticipant *controller, int playerId, const GameEventStorage &ges);
    /// #2325: true when @p viewer is the admin seat controlling the test player @p playerId, so it sees what that
    /// player sees (its hand, prompts and other private events).
    bool controlsTestPlayer(const Server_AbstractParticipant *viewer, int playerId) const;
    /// CR 722: the player controlling @p playerId's turn right now, or -1.
    int turnControllerOf(int playerId) const;
    /// CR 722.2 / 701.19: the player who makes @p searcher's choices while @p searcher searches their own library
    /// (Opposition Agent: the controller of the latest-timestamp battlefield static that affects @p searcher), else
    /// null.
    Server_Player *searchControllerOf(const Server_Player *searcher) const;
    bool controlsTurnOf(const Server_AbstractParticipant *viewer, int playerId) const;
    /// CR 722.2: the player whose turn @p viewer controls right now (whose view @p viewer also gets), or -1.
    int turnControlledBy(const Server_AbstractParticipant *viewer) const;
    /// CR 722.2: true while @p viewer controls @p playerId during an open search question (Opposition Agent), or
    /// acts for the search responder (turn/test control), so @p viewer also sees what @p playerId can see.
    bool controlsSearchOf(const Server_AbstractParticipant *viewer, int playerId) const;
    /// CR 722.2: the player whose search @p viewer controls right now (whose view @p viewer also gets), or -1. Includes
    /// whoever controls the search responder's turn or test seat.
    int searchControlledBy(const Server_AbstractParticipant *viewer) const;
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
    /// #2325: the test player @p playerId if @p controller controls it and the server still allows test players.
    Server_AbstractParticipant *controlledTestPlayer(const Server_AbstractParticipant *controller, int playerId) const;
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
    /// #3229: applyAdvisorySbas once more after the server changed the step by itself, so a creature whose bonus ended
    /// with the step dies now, not with the next command. What dies because the combat ended joins the record of the
    /// combat damage or resolve before it when that can still be undone, so one undo takes back both.
    void applySbasAfterStepChange(GameEventStorage &ges);
    /// True while autoPassSteps runs. What ends with the combat then leaves its state-based actions to the
    /// applySbasAfterStepChange that follows, where everything that ended in the step change counts together.
    bool passingSteps = false;
    SbaState &getSbaState();
    /// Until-end-of-turn buffs from automated Pump/PumpAll (see EndOfTurnBuff). Cleared when the turn changes,
    /// and a card's buffs are dropped when it leaves the battlefield.
    /// TOKEN-ATEOT: what the next end step does to tokens a Token link made (`AtEOT$`). Bookkeeping only: a duty whose
    /// token has left the battlefield does nothing and is dropped when the end step comes.
    const QList<EndStepDuty> &getEndStepDuties() const;
    /// EndStepDuty::source of the exile that comes with Unearth (CR 702.84a), and the reason of its notice.
    static constexpr char UNEARTH_DUTY[] = "unearth";
    void addEndStepDuty(EndStepDuty duty);
    /// Removes the duties of @p playerId on card @p cardId; with @p source set, only the ones it made.
    void removeEndStepDuty(int playerId, int cardId, const QString &source = QString());
    /// Undo of a duty that ran: puts @p duty back exactly as it was (not re-timed by the phase it is put back in).
    void reinstateEndStepDuty(const EndStepDuty &duty);
    /// The duties due at @p moment (an end step: not ones made during it), removed from the list. A duty of a player
    /// who left the game is dropped here, never run (CR 800.4a).
    QList<EndStepDuty> takeDueEndStepDuties(DutyMoment moment);
    /// The number the next PassedMoment gets, and that of the last one (-1: none yet).
    int nextMomentId() const;
    int lastMomentId() const;
    /// The first moment that can still end the Effects (the control changes) that run now. While the turn changes this
    /// is one already noted: they end after creatures may have died from what ended before them.
    int effectsNextMoment() const;
    int controlNextMoment() const;
    /// Whether @p effect, which ended or left when @p from was the next moment, would have ended by itself since. A
    /// delayed trigger is armed by the end of a turn, as a running one is.
    bool lapsedSince(EffectStatic &effect, int from) const;
    /// The undo of what duties did at the moment numbered @p id. An end step's duties are then still to come, also when
    /// the turn has ended since.
    void takeDutyMomentBack(int id);
    /// An undo took the game back to before the moments numbered @p from up to, not including, @p to.
    void takeMomentsBack(int from, int to);
    /// The permanent @p duty is about to act on, wherever it is now (null: it left the battlefield, came back as a new
    /// object, or phased out: a phased-out permanent does not exist) and, in @p controller, the player who controls it
    /// now. @p includePhasedOut is only for restoring an unearth duty that undo returned while its card is phased out,
    /// so the normal gate skips and spends it at the due moment.
    Server_Card *
    endStepDutyCard(const EndStepDuty &duty, Server_Player **controller = nullptr, bool includePhasedOut = false) const;
    const QList<EndOfTurnBuff> &getEotBuffs() const;
    /// Points buffs whose token was made again by undo (same stable serial) at the new object's place.
    void rebindEndOfTurnBuffs() const;
    /// TIMESTAMPS (CR 613.7): monotonically increasing timestamp allocated for permanents, attachments,
    /// EffectStatics, ControlEffects, and EndOfTurnBuffs (1+; 0 means unstamped).
    quint64 nextTimestamp();
    /// The next number in the order choices are made (1+; 0 means no choice). A ChooseDirection kept on a permanent
    /// stores it, and the latest choice still on the battlefield is the one that applies. Never reused, so an undo
    /// restores the permanent's own number and leaves the counter alone.
    quint64 nextChoiceSequence();
    /// LAYER-2-CONTROL (CR 613.1b, 613.7): unified control-changing effects ordered by timestamp and Duration.
    const QList<ControlEffect> &getControlEffects() const;
    /// Adds @p entry under a fresh unique effectId (stamping nextTimestamp() if timestamp == 0) and returns it.
    int addControlEffect(ControlEffect entry);
    /// Removes the ControlEffect with @p effectId (undo); returns true if found and removed.
    bool removeControlEffect(int effectId);
    /// #3012: puts back @p effects, noted before their subject left the battlefield, on @p card, the same permanent
    /// brought back by an undo. Ids, timestamps and durations stay as they were. Effects that last as long as their
    /// source stays (Sower of Temptation) follow a source that comes back in the same undo, whichever returns first.
    /// What ended at a moment since number @p from stays over.
    void restoreControlEffects(Server_Card *card, const QList<ControlEffect> &effects, int from);
    /// Syncs StaticAura ControlEffects from current board statics, preserving timestamps and effectIds.
    void syncStaticControlEffects(const QList<ControlEffect> &activeAuras);
    /// Removes all ControlEffects whose duration expired at any moment in @p moments; returns true if any removed.
    bool expireControlEffects(const QList<serverrules::DurationMoment> &moments);
    /// Records a ManualOverride at nextTimestamp() when a permanent is dragged by hand between battlefields.
    void noteManualControlOverride(Server_Card *card, int controllerId);
    /// True while an automated Layer 2 / GainControl move is in progress (not a manual drag).
    bool isAutomatedControlChange() const;
    /// True while evaluateLayer2 is running on this game.
    bool isEvaluatingLayer2() const;
    /// RAII guard marking automated changeController calls so Server_Card::setZone does not record ManualOverride.
    struct ScopedAutomatedControlChange
    {
        Server_Game *game;
        explicit ScopedAutomatedControlChange(Server_Game *_game);
        ~ScopedAutomatedControlChange();
        ScopedAutomatedControlChange(const ScopedAutomatedControlChange &) = delete;
        ScopedAutomatedControlChange &operator=(const ScopedAutomatedControlChange &) = delete;
    };
    /// Evaluates Layer 2 across all live battlefields under a per-game re-entrancy guard: prunes departed objects
    /// and ended whileSource effects, picks the highest-timestamp live ControlEffect (or defaultControllerId), and
    /// calls changeController when currentController != effectiveController. Returns true if any card moved.
    bool evaluateLayer2(GameEventStorage &ges, const char *noticeReason = nullptr);
    void addEotBuffs(const QList<EndOfTurnBuff> &buffs);
    /// Removes one buff per entry of @p buffs (the exact ones, as an undo needs).
    void removeEotBuffs(const QList<EndOfTurnBuff> &buffs);
    /// @p cardKey (the leaving card's identity) lets a granted leaves-the-battlefield trigger outlive the buff for the
    /// one command that moved the card (see departedTriggerBuffs).
    void pruneEotBuffsOf(int playerId, int cardId, Server_Card *card = nullptr);
    /// #3010: a buff that started on a spell stays with it as it resolves onto the battlefield (CR 400.7a), as that
    /// resolve is taken back to the stack, and as the spell changes controller there. holdStackBuffs is called with
    /// the place the card leaves, settleStackBuffs once it is in its new zone.
    void holdStackBuffs(int playerId, int cardId, Server_Card *card);
    void settleStackBuffs(Server_Card *card);
    /// A resolve undo puts the spell's rules state back, zone-change count included; its buffs are still its own.
    void restampStackBuffs(const Server_Card *card);
    /// Buffs that granted triggers to a card that just left a battlefield, by the card's identity: the leaver's
    /// "when this dies" is judged from them. Transient (cleared once the command's triggers are offered).
    const QList<QPair<quintptr, EndOfTurnBuff>> &getDepartedTriggerBuffs() const;
    void clearDepartedTriggerBuffs();
    /// PUMP-DURATIONS: whether the source of a `whileSource` buff still meets its condition.
    bool buffSourceHolds(const EndOfTurnBuff &buff) const;
    /// #3563: what runs on @p card, or names it or lasts only while it stays, on @p playerId's battlefield now. Null
    /// when nothing does.
    std::shared_ptr<const LeftEffects> effectsLeavingWith(const Server_Card *card, int playerId) const;
    /// A permanent undo put back that is a new object (a token) or has a new id (it was stolen or in a library).
    struct ReturnedAs
    {
        int playerId = -1; ///< what other undo entries still name it by
        int cardId = -1;
        quintptr key = 0;
        int zoneChanges = 0;
        QPointer<QObject> now; ///< the Server_Card it is now
        quintptr nowKey = 0;   ///< its address and id, to follow it when it leaves and returns again
        int nowCardId = -1;
    };
    QList<ReturnedAs> returnedAs; ///< oldest first
    /// Undo put @p card back for @p snap: effects kept with other permanents find it under what it was before.
    void noteReturned(const ResolveSnapshotCard &snap, Server_Card *card);
    /// Points what @p buff names besides its own permanent at the cards those are now. The returns before
    /// @p returnsBefore are older than the names in it: a later token can have the address of one that is gone.
    void nameReturned(EndOfTurnBuff &buff, int returnsBefore) const;
    /// The undo of effectsLeavingWith: each snapshot with the card that is back.
    void restoreLeftEffects(const QList<QPair<const ResolveSnapshotCard *, Server_Card *>> &cards);
    /// The undo of @p step made its tokens again: what names one of them, in a running effect or in the undo history,
    /// names the new object.
    void nameTokensAgain(const ResolveUndoStep &step);
    /// The effects an undo of deaths may have to put back, as they are now.
    std::shared_ptr<EffectsBeforeDeaths> effectsBeforeDeaths();
    /// Where the newest record's ended-effect notes stood before a state-based-action pass.
    struct EndedEffectNotes
    {
        int recordId = -1;
        int endedEffects = 0;
        int droppedObjects = 0;
    };
    EndedEffectNotes endedEffectNotes() const;
    /// Moves the ended-effect notes added to the marked record since the mark onto @p record, the state-based actions
    /// that ended them.
    void moveEndedEffectNotes(const EndedEffectNotes &mark, ResolveRecord &record);
    /// Whether @p effect is noted as ended on @p record or on a newer record (an SBA record its note was moved to).
    bool endedEffectNoted(const ResolveRecord &record, int effectId) const;
    /// How many objects of @p effect are noted as dropped on @p record or on a newer record.
    int droppedObjectCount(const ResolveRecord &record, int effectId) const;
    /// The record server_sba.cpp is building for the state-based actions now running, else null.
    ResolveRecord *sbaRecord = nullptr;
    /// Notes on @p record each effect of @p before, what ran before it, that has ended with it and can run again.
    void keepEndedEffects(ResolveRecord &record, const EffectsBeforeDeaths &before);
    /// The combat damage just recorded may end effects of @p before. They end with the recompute and the state-based
    /// actions after the command; settleEffectsOfDeal then keeps them in its record, or makes its undo refuse.
    void watchEffectsOfDeal(const std::shared_ptr<EffectsBeforeDeaths> &before);
    void settleEffectsOfDeal();
    std::shared_ptr<EffectsBeforeDeaths> effectsBeforeDeal; ///< between those two
    /// #3229: why undoing @p deaths, the state-based actions after a step change, would not bring back every temporary
    /// effect of @p buffs and @p effects, what ran before them (empty: it does).
    QString endedForGoodWith(const ResolveRecord &deaths,
                             const QList<EndOfTurnBuff> &buffs,
                             const QList<EffectStatic> &effects);
    /// FX-S1: the statics of resolved Effects that last until end of turn (ids only; see EffectStatic). Read by the
    /// P/T, keyword and combat-restriction computes, dropped when the turn ends and when their source or
    /// controller leaves.
    const QList<EffectStatic> &getEffectStatics() const;
    /// CR 608.2h: @p card is about to leave the battlefield; keeps @p origin for the effects that copy it (the one
    /// permanent they remember) after it has gone.
    void noteLeftCopyOrigin(const Server_Card *card, const CopyOriginPtr &origin);
    /// EXCHANGE-TEXT-BOX: the live text-box exchanges (server_text_box_swap.h); entries whose permanents are gone are
    /// ignored by serverrules::faceOf.
    QList<TextBoxSwap> &textBoxSwaps();
    const QList<TextBoxSwap> &textBoxSwaps() const;
    /// Adds @p entry under a fresh id (FX-S3) and returns it.
    int addEffectStatic(EffectStatic entry);
    /// #3083: keeps an EffectStatic::spellCopy snapshot for the rest of the game, so a card pointer read from an
    /// effect stays valid after the effect has ended.
    void keepSpellCopy(const std::shared_ptr<Server_Card> &card);
    void removeEffectStatic(const EffectStatic &entry);
    void pruneEffectStatics(GameEventStorage &ges);
    /// DELAY-S1: whether the offer of delayed trigger @p effectId is still on some stack.
    bool delayedOfferPending(int effectId) const;
    /// DELAY-S1: the delayed trigger @p id made its offer; it offers nothing more.
    void markEffectStaticFired(int id, const QString &triggerSvar = QString());
    void removeEffectStaticById(int id);
    /// EXILED-WITH (CR 400.7): a spell that became a permanent is a new object; the records of what its cost exiled
    /// (made while it was @p from) follow it to @p to. Undo of the resolve moves them back the same way.
    void restampExiledWithRecords(const Server_Card *card, int from, int to);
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
    /// CHOOSESOURCE-PREVENT: a shield tied to a chosen source counts when @p source is that source; with no @p source
    /// (damage whose source the caller doesn't know) it counts too, so a caller that only refuses on a shield still
    /// does.
    ///
    /// @p reflectOnly counts only the shields that redirect the damage (EndOfTurnBuff::preventReflect): a redirection
    /// effect still applies to damage that can't be prevented (CR 615.12), where a prevention shield does nothing.
    int preventShieldOf(int playerId, int cardId, const Server_Card *source = nullptr, bool reflectOnly = false) const;
    /// Whether the combat damage step is dealing damage now: a `CombatDamage$ True` shield counts only then.
    bool inCombatDamageStep() const
    {
        return combatDamageStep;
    }
    void setCombatDamageStep(bool on)
    {
        combatDamageStep = on;
    }
    /// Whether @p buff stops damage dealt by @p source (a shield without a chosen source stops any).
    static bool preventShieldFrom(const EndOfTurnBuff &buff, const Server_Card *source);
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
    /// S2a2: the starting player, fixed when every player has kept (Forge `Count$StartingPlayer`), -1 before then.
    int getStartingPlayer() const
    {
        return startingPlayerId;
    }
    /// KW-OPENING-HAND: true once every player has kept; the opening hands and the starting player are fixed then.
    bool isPregameComplete() const
    {
        return startingPlayerId >= 0;
    }
    /// KW-OPENING-HAND: whether @p playerId has already kept their opening hand this game.
    bool hasKeptOpeningHand(int playerId) const;
    /// KW-OPENING-HAND: a mulligan is allowed for a player who has not kept yet, even after the first step change.
    bool canMulligan(int playerId) const;
    /// KW-OPENING-HAND: records @p playerId's keep, broadcasts their kept status, and fixes the starting player on
    /// the last keep. Returns false when the player is not seated or has conceded. Idempotent. Does not offer
    /// opening-hand effects itself.
    bool keepOpeningHand(int playerId, GameEventStorage &ges);
    /// KW-OPENING-HAND: legacy clients do not send Command_KeepHand; the first step change or turn pass fixes the
    /// hands (including empty ones) and starting player so opening-hand effects are asked then, as on develop, while
    /// unkept players can still mulligan until their own keep or first action.
    void fixOpeningHandsAtStepOrTurn();
    /// KW-OPENING-HAND: removes @p playerId's pending opening-hand question and snapshot before a mulligan moves
    /// their hand; refreshOpeningHandQuestionAfterMulligan asks about the new hand.
    void suspendOpeningHandQuestionForMulligan(int playerId, GameEventStorage &ges);
    /// KW-OPENING-HAND: snapshots @p playerId's new hand after a mulligan and re-queues its opening-hand asks when
    /// the pregame has already offered opening-hand effects.
    void refreshOpeningHandQuestionAfterMulligan(int playerId, GameEventStorage &ges);
    /// KW-OPENING-HAND: the ask list for @p ownerId's hand as it stands, limited to cards in their kept snapshot.
    QList<QPair<int, int>> openingHandAsksForOwner(int ownerId) const;
    /// KW-OPENING-HAND: fixes the starting player when every seated, non-conceded player has kept. Returns whether
    /// the pregame ended on this call.
    bool finishPregameIfReady();
    /// S2a2: how many turns @p playerId has taken (Forge `Count$YourTurns`), extra turns included.
    int getTurnsTaken(int playerId) const
    {
        return turnsTaken.value(playerId);
    }
    /// ECHO: the game timestamps of @p playerId's previous and most recent upkeep start ({0, 0}: none yet).
    QPair<quint64, quint64> getUpkeepMarks(int playerId) const;
    /// Whether the current turn is an extra turn (Forge `Condition$ ExtraTurn`).
    bool isExtraTurn() const;
    DayTime getDayTime() const
    {
        return dayTime;
    }
    /// Storied: whether @p playerId has an enduring story; unset when this game does not track it.
    std::optional<bool> hasEnduringStory(int playerId) const
    {
        if (enduringStory.contains(playerId)) {
            return true; // a latch that was seen is true whether or not later checks were skipped
        }
        if (!enduringStoryTracked) {
            return std::nullopt;
        }
        return false;
    }
    void setDayTime(DayTime value)
    {
        dayTime = value;
    }
    /// D5 DURATION-SWEEP: ends every timed effect that is over at @p moment: until-end-of-turn buffs, effect statics
    /// and delayed triggers, and (after a TurnStart sweep) control gained for a turn. Each group that ends is announced
    /// in one notice and sent before the next ends, so @p ges comes back empty. TurnEnd and TurnStart are swept from
    /// the turn hooks, in that order, and include the seats of departed players the change passed over
    /// (turnEndMoments / turnStartMoments). EndOfCombat: see serverrules::expireEndOfCombatEffects.
    void sweepDurations(const serverrules::DurationMoment &moment, GameEventStorage &ges);
    /// The moments at which the turn that just ended ended, in order: the outgoing player's turn, then the turn of
    /// every departed seat passed over (CR 800.4m: it would have begun and is over at once). Valid inside turn hooks.
    QList<serverrules::DurationMoment> turnEndMoments() const;
    /// The turns that began in the change, in order: each departed seat passed over, then the new active player's.
    QList<serverrules::DurationMoment> turnStartMoments() const;
    /// Bumped when each turn begins (PW-LOYALTY reads it for "once per turn").
    int getTurnEpoch() const;
    /// ActivationLimit$ of an Effect's trigger (no permanent to count on): offers made this turn under @p key.
    int effectOfferCount(const QString &key, int epoch) const;
    void addEffectOffer(const QString &key, int epoch);
    void removeEffectOffer(const QString &key, int epoch);
    int getActivePhase() const
    {
        return activePhase;
    }
    void setActivePlayer(int newPlayer);
    /// @p turnChange: the phase is being left as part of a turn change, so the phase that is ending belonged to
    /// `turnChange.outgoingPlayer`, not to the player set as active first.
    void setActivePhase(int newPhase, bool turnChange = false);
    /// Step auto-advance (not priority auto-pass): after a hand draw in the draw step, a confirm of the attackers or
    /// blockers, or combat damage, moves on to the next step when nothing waits on a player; unconfirming moves back.
    /// Only with automated card effects. @p handDraw is true right after the active player drew by hand;
    /// @p combatConfirmed after a confirm or unconfirm of the combat (only then does it move back a step).
    /// A player's stop on the draw step or end of combat keeps the game there. Before the first step change the
    /// command's events queued in @p ges are sent, so clients see them before the new step.
    /// @p turnStart: a turn just began (pass turn); untap, upkeep and draw then run by themselves up to main 1, the
    /// server drawing the turn's card, and stop only where something waits or a player has a stop. A held chain resumes
    /// from where it stopped, and so does one begun by a manual step into a draw step that has not drawn yet.
    void autoPassSteps(GameEventStorage &ges, bool handDraw, bool combatConfirmed = false, bool turnStart = false);
    /// True once after a turn began, then false: the command that passed the turn runs the begin chain.
    bool takeTurnStart();
    /// COMBAT-UNDO: the capture of the step hops autoPassSteps is making after a combat damage deal (null otherwise).
    CombatAdvance *activeCombatAdvance() const;
    /// Starts the capture before the first automatic hop out of the combat damage step, when the last resolve is the
    /// deal that put the game there; finishCombatAdvance ends it when autoPassSteps returns.
    void beginCombatAdvance();
    void finishCombatAdvance();
    /// Ties @p advance to the last resolve record.
    void attachCombatAdvance(const std::shared_ptr<CombatAdvance> &advance);
    /// Turn change: the snapshots of an earlier turn can never be used.
    void dropCombatAdvances();
    /// COMBAT-UNDO: the rewind of an automatic step change. Sets the phase without any hook (no trigger offers, no
    /// stop notices, no expiry), gives back the per-turn "already offered / announced" bits and the pending phase
    /// skips, and tells the clients.
    void rewindStep(int phase,
                    int offeredPhases,
                    int stopsNotified,
                    const QList<PhaseSkipState> &phaseSkips,
                    GameEventStorage &ges);
    /// Whether this turn's history was edited since @p snapshot was taken (an edit copies it, see editTurnHistory).
    bool turnHistoryChangedSince(const std::shared_ptr<const rules::TurnHistory> &snapshot) const;
    int getOfferedPhasesThisTurn() const;
    int getStopsNotifiedThisTurn() const;
    /// SKIP-PHASE: the pending skips, and putting them back (COMBAT-UNDO takes a hop that used one back). The game's
    /// lock is held by the caller.
    QList<PhaseSkipState> phaseSkipsSnapshot() const;
    void restorePhaseSkips(const QList<PhaseSkipState> &entries);
    /// Text that changes when a step change did more than move on: extra or skipped phases used, anything waiting.
    QString stepBookkeepingDigest() const;
    /// COMBAT-UNDO: put an expired effect back at the place it had in its list.
    void insertEffectStaticAt(int index, const EffectStatic &entry);
    /// #3076: starts again the effects that ended when @p record moved the card they watch; called once undo put it
    /// back. #3541: gives an effect that went on without a card that card again.
    /// @p spellBack: the resolved spell on the stack again (a new object when it was a copy).
    void restoreEndedEffects(const ResolveRecord &record, Server_Card *spellBack, GameEventStorage &ges);
    /// Undo: a buff that ended runs again, in the order the buffs were made.
    void putEotBuffBack(const EndOfTurnBuff &buff);
    /// Whether a step auto-advance was held back in the current step of this turn by a trigger, stack item or prompt
    /// that no longer waits, so the hop should be finished now (cockatrice-commander#640).
    bool heldHopReady() const;
    /// Whether a prompt, a stack item or an un-offered trigger event is waiting on a player.
    bool stepsWaitOnPlayer() const;
    /// The triggers offered on the stacks of the players still in the game (nobody could clear another's), and with
    /// @p abilities the activated abilities too. Reads the stacks only.
    QList<const Server_Card *> waitingTriggers(bool abilities = false) const;
    /// The stops a player set (bit n = phase n); 0 for none.
    quint32 getPhaseStops(int playerId) const;
    /// Replaces a player's stops; bits above the last phase are dropped.
    void setPhaseStops(int playerId, quint32 mask);
    qint64 generateArrowId();
    void removeArrows(int newPhase, bool force = false);
    /// #3313: whether a player's command to pass a step or the turn is refused because a trigger waits on a stack (a
    /// step can't end before that, CR 500.2). Tells the table which trigger, whose it is and how to clear it. Every
    /// command that passes asks this; the server's own moves (an effect, a concession, a departure) never do, so they
    /// can't get stuck. A judge is never refused, nor a command a judge gives for a player.
    bool refusePass(const Server_AbstractParticipant *asker, GameEventStorage &ges) const;
    /// A player's pass-turn: halts at the first skipped phase another player has a stop on, else nextTurn().
    /// Returns true when it halted.
    bool passTurn(bool force = false);
    /// Ends the turn. Commander rules: cleanup runs once and holds the turn while the active player's hand is over
    /// their limit (see handSizeHeldPlayer()), unless @p force (a judge's pass) says to go on anyway. Any ruleset:
    /// a trigger offered in the cleanup step also holds the turn until it is dealt with (CR 514.3a).
    void nextTurn(bool force = false);
    /// The player whose cleanup is held for discarding down to their maximum hand size; -1 when none.
    int handSizeHeldPlayer() const;
    /// The player whose cleanup is held for an offered trigger still on the stack; -1 when none.
    int cleanupTriggerHeldPlayer() const;
    /// A player's choice to keep an oversized hand: lifts the hold and finishes the turn. False when @p playerId is
    /// not the held player.
    bool keepHandSize(int playerId, GameEventStorage &ges);
    /// After a command: releases the hold once the held player's hand is within their (re-evaluated) limit.
    /// True when the turn went on.
    bool releaseHandSizeHoldIfMet(GameEventStorage &ges);
    /// After a command: releases a cleanup-trigger hold once nothing is offered on the stack any more, running
    /// cleanup again. True when the turn went on.
    bool releaseCleanupTriggerHoldIfMet(GameEventStorage &ges);
    /// EndTurn (CR 723): ends the turn at once and goes to the cleanup step, so neither the end step's triggers nor
    /// its stops come up. Anything still unfinished of the turn is skipped; cleanup and the next turn run as
    /// nextTurn().
    void endTurnToCleanup();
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
    /// EXTRA-TURNS: queue @p count extra turns for @p playerId, taken after the current turn, most recent first;
    /// @p skipUntap starts each without its untap step (`AddTurn | SkipUntap$ True`), and @p delayedTrigger is
    /// registered as an EndOfTurn delayed trigger when each extra turn begins (`AddTurn | ExtraTurnDelayedTrigger$`).
    void addExtraTurns(int playerId, int count, bool skipUntap = false, const EffectStatic *delayedTrigger = nullptr);
    /// Removes the @p count most recently queued extra turns of @p playerId (undo). False, changing nothing, when
    /// fewer are still queued (one of them already started).
    bool removeExtraTurns(int playerId, int count);
    QList<int> getExtraTurnQueue() const;
    /// Makes @p playerId skip their next @p count turns (extra turns included).
    void addTurnsToSkip(int playerId, int count);
    /// Undo of addTurnsToSkip; false, changing nothing, when fewer than @p count are left to skip.
    bool removeTurnsToSkip(int playerId, int count);
    int getTurnsToSkip(int playerId) const;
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
    /// An extra end step queued after the end step (`AddPhase | AfterPhase$ End of Turn`) begins as the turn is passed:
    /// the end step is finished, and the step starts again with its triggers and stops. True when it began.
    bool beginExtraEndStep();
    /// True once the AddPhase entry @p id has redirected at least once, or no longer exists (every copy used):
    /// checkUndo()'s read-only half of removeExtraPhase().
    bool extraPhaseStarted(int id) const;
    int getExtraPhaseQueueSize() const;
    /// True once the postcombat main phase has been left this turn (an extra combat or main phase after it included).
    bool hasMainTwoEndedThisTurn() const;
    /// SKIP-PHASE: @p playerId skips the step or phase @p firstPhase..@p lastPhase as @p span says. The next move
    /// into or past it uses a skip (a manual jump past it included). Returns the entry id, for undo.
    int addPhaseSkip(int playerId, int firstPhase, int lastPhase, PhaseSkipSpan span);
    /// Same, for a skip that covers several separate phases at once (`Phase$ Main`: 3 and 9): one bit per server
    /// phase number.
    int addPhaseSkip(int playerId, quint32 phaseMask, PhaseSkipSpan span);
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

    bool rewindResyncPending = false;
    void sendSpliceOffer(const PendingResolve &offer, GameEventStorage &ges);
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
    bool isDraftEvent() const
    {
        return draftEvent;
    }
    bool isDraftComplete() const
    {
        return draftComplete;
    }
    /** The seats the running draft locked; empty before it starts. Caller holds gameMutex. */
    QStringList getDraftSeats() const
    {
        return draftSeats;
    }
    /** Locks the draft's seats, so no one else may join as a player. Takes gameMutex. */
    void setDraftSeats(const QStringList &seats);
    /** @brief The draft is over: the Draft Commander game may start. Takes gameMutex. */
    void setDraftComplete(bool complete);
    bool isSealedCommander() const
    {
        return sealedCommander;
    }
    int getPrereleaseEventId() const
    {
        return prereleaseEventId;
    }
    /** @brief Marks this game as a match of prerelease event @p eventId that only @p players may sit in. */
    void setPrereleaseMatch(int eventId,
                            const QStringList &players,
                            bool commanderSealed = false,
                            bool draftEvent = false,
                            const CommanderLimitedConfig &rules = {});

    /** @brief The match result strategy (non-owning). */
    Server_MatchResultStrategy *getMatchResultStrategy() const
    {
        return matchResultStrategy.data();
    }
    /** @brief Replace the match result strategy; takes ownership of @p strategy. */
    void setMatchResultStrategy(Server_MatchResultStrategy *strategy);
    /** @brief The prerelease match's draw offer (cockatrice-commander#721). Refused outside a prerelease match. */
    Response::ResponseCode offerDraw(int playerId, GameEventStorage &ges);

private:
    /// Why @p playerId cannot take part in a draw: no game has started yet, or they are out of it. RespOk when they
    /// can.
    Response::ResponseCode drawVoteRefusal(int playerId) const;

public:
    /** @brief Accepts the opponent's pending draw offer: the match ends as a draw and the game closes. */
    Response::ResponseCode acceptDraw(int playerId, GameEventStorage &ges);
    /** @brief Any other game action withdraws a pending draw offer. */
    void withdrawDrawOffer(GameEventStorage &ges);
    /** @brief Closes a game the event ended (its round clock ran out): no more commands, the table is gone. */
    void forceClose();
    /** @brief Whether the game has been closed (it is deleted once the event loop runs). */
    bool isGameClosed() const
    {
        return gameClosed;
    }

    /** @brief Get the current game lifecycle strategy (non-owning). */
    Server_GameLifecycleStrategy *getLifecycleStrategy() const
    {
        return lifecycleStrategy.data();
    }
};

#endif
