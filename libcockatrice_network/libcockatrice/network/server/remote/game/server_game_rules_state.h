#ifndef SERVER_GAME_RULES_STATE_H
#define SERVER_GAME_RULES_STATE_H

/// The game-wide rules state Server_Game keeps privately (moved out of server_game.cpp so the undo snapshot code in
/// game_state_rules.cpp can read and write it). Include only from server_game.cpp and game_state_rules.cpp.

#include "server_abilities.h"
#include "server_buff_store.h"
#include "server_card_effects.h"
#include "server_combat.h"
#include "server_commander_party.h"
#include "server_effect_statics.h"
#include "server_enter_copy.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_journal.h"
#include "server_play_permissions.h"
#include "server_prompt.h"
#include "server_restart.h"
#include "server_rules_support.h"
#include "server_sba.h"
#include "server_stack_service.h"
#include "server_text_box_swap.h"
#include "server_trigger_offers.h"
#include "server_turn_hooks.h"
#include "server_turn_service.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <functional>
#include <memory>
#include <optional>

/// Members Server_Game names by reference, so server_game.h does not need their headers. Not rules state: the
/// snapshot code handles each on its own.
struct Server_Game::HeldMembers
{
    ServerJournal journal;
    Server_CommanderParty commanderParty;
    QList<TriggerEvent> pendingTriggerEvents;
    StackService stackService;
    TurnService turnService;
    BuffStore buffsService;

    explicit HeldMembers(Server_Game &game) : stackService(game), turnService(game), buffsService(game)
    {
    }
};

struct Server_Game::RulesState
{
    struct TurnChange
    {
        int outgoingPlayer = -1;
        int outgoingTurn = 0;
        QList<int> skippedSeats;
    };

    struct ExtraPhaseEntry
    {
        int id = 0;
        int afterPhase = -1;
        int startPhase = -1;
        int exitPhase = -1;
        int followedByPhase = -1;
        int remaining = 1;
        bool active = false;
        int capturedResumePhase = -1;
        std::function<void()> onStart;
    };

    struct ExtraPhaseRedirect
    {
        bool began = false;
        int exitPhase = -1;
        int origin = -1;
    };

    struct PhaseSkipEntry
    {
        int id = 0;
        int playerId = -1;
        /// The server phase numbers this skips, one bit each: combat is 4..8, `Phase$ Main` is both mains (3 and 9).
        quint32 phaseMask = 0;
        PhaseSkipSpan span = PhaseSkipSpan::NextOne;
        bool live = true;
        bool used = false;
    };
    /// One paid `IgnoreEffectCost$`: `playerId` ignores the statics of the source while it is the same object (its
    /// battlefield timestamp) and the turn is `turnEpoch`.
    struct IgnoredEffect
    {
        int playerId = -1;
        /// The source's stable serial (Server_Card::getSerial), not its address: a token source is deleted once it
        /// leaves, and another card can be made at that address.
        quintptr sourceSerial = 0;
        quint64 timestamp = 0;
        int turnEpoch = 0;
        /// The id of the resolve record of the first search it allowed; -1 before. The ignore counts as used while that
        /// resolve waits for an answer or stays in the history, so undoing the resolution frees it again.
        int usedAtRecord = -1;
        bool operator==(const IgnoredEffect &) const = default;
    };
    /// A queued extra turn: whose it is, whether its untap step is skipped (`AddTurn | SkipUntap$ True`), and any
    /// delayed trigger (`AddTurn | ExtraTurnDelayedTrigger$`) registered when that extra turn begins.
    struct PendingExtraTurn
    {
        int playerId = -1;
        bool skipUntap = false;
        std::optional<EffectStatic> delayedTrigger;
    };

    mutable std::unique_ptr<gaplog::GapRecorder> gapRecorderPtr;
    int gapFlushDeadline = -1;
    QList<ResolveRecord> resolveHistory;
    int nextResolveRecordId = 1;    ///< Next ResolveRecord::id
    QList<int> publishedResolveIds; ///< ids last sent in Event_ResolveHistoryChanged (empty: none sent / cleared)
    int resolvesRecorded = 0;
    std::optional<PendingResolve> pendingResolve;
    /// A restart asked for by an effect; beginNewGame runs it from the epilogue of the same command (never inside the
    /// resolving effect: the restart deletes the stack). Snapshotted so undo before the epilogue drops it; once it
    /// runs, beginNewGame clears the history.
    std::optional<RestartRequest> pendingRestart;
    int nextPromptId = 1;
    /// SPLICE: the open splice offers. They are kept apart from pendingResolve, which the whole table can notice (it
    /// refuses other resolves, holds triggers and undo entries): only the caster may know an offer was made.
    QList<PendingResolve> spliceOffers;
    QMap<int, int> sentSpliceOffers;    ///< the offers the clients were sent: prompt id -> responder (not snapshotted)
    bool spliceOfferSent = false;       ///< this command sent one: a question of the table's may have to go on top
    bool spliceOfferHidden = false;     ///< another question closed: the client may have lost an open offer
    int nextSpliceOfferId = 0x40000000; ///< ids of their own: a gap in nextPromptId would give an offer away
    CombatState combatState;
    int combatSerial = 0;     ///< Server_Game::getCombatSerial
    int lastCombatSerial = 0; ///< the last number given out; no undo takes it back
    QList<StackRef> stackOrder;
    bool stackDirty = false;
    quint64 commandSerial = 0;          ///< Server_Game::markCommandStart counts commands; no undo takes it back
    QList<int> publishedStackResolvers; ///< StackService::stackResolvers as clients were last told
    bool hasLastRemovedStack = false;
    StackRef lastRemovedStack;
    int lastRemovedStackIndex = 0;
    /// (player, card) -> the StackRef batch the card last left a stack with, for an undo that puts it back.
    QHash<QPair<int, int>, quint64> leftStackBatches;
    QList<QPair<int, int>> pendingCastChoices;
    EnterPromptQueue enterPrompts;
    QSet<QPair<const QObject *, int>> manualTappedOnMove;
    int resolveDepth = 0;
    int commandResolveDepth = 0;
    bool resolveEntered = false;
    QHash<int, QList<rules::SpellFacts>> spellsCastThisTurn;
    /// `Count$YouCastThisGame`: spells each player has cast this game (never reset by a turn).
    QHash<int, int> spellsCastThisGame;
    /// The trigger offers a spell's cast made, by (caster id, spell card id), so taking the cast back can
    /// withdraw them. Dropped at the start of each turn.
    QHash<QPair<int, int>, QList<QPair<int, int>>> castOffers;
    std::shared_ptr<rules::TurnHistory> turnHistory = std::make_shared<rules::TurnHistory>();
    std::shared_ptr<const rules::TurnHistory> lastTurnHistory = std::make_shared<rules::TurnHistory>();
    QHash<QString, QPair<int, int>> effectOffers;
    std::shared_ptr<const rules::TurnHistory> historyAtCommandStart = turnHistory;
    int turnHistoryEpoch = 0;
    int counterActor = -1;
    serverrules::PlayPermissionBook playBook;
    QHash<const QObject *, int> sagaReadAhead;
    bool sagaLoreWatchOpen = false;
    mutable QList<EndOfTurnBuff> eotBuffs;
    QList<QPair<quintptr, EndOfTurnBuff>> departedTriggerBuffs;
    int nextEffectId = 0;
    quint64 nextTimestamp = 0;
    quint64 nextChoiceSequence = 0; ///< Server_Game::nextChoiceSequence(): the order direction choices were made in
    QList<EffectStatic> effectStatics;
    /// (player id, card id) of the command-zone card a lasting (not permanent) Effect carries abilities on;
    /// pruneEffectStatics moves it away once the effect is gone.
    QList<QPair<int, int>> abilityEmblems;
    QList<TextBoxSwap> textBoxSwaps;
    /// The EffectStatic::spellCopy snapshots (Server_Game::keepSpellCopy).
    QList<std::shared_ptr<Server_Card>> keptSpellCopies;
    /// The effect lines clients last got (Event_EffectsChanged), so a change is sent once.
    QStringList sentEffectLines;
    QList<ControlEffect> controlEffects;
    int nextControlEffectId = 1;
    bool evaluatingLayer2 = false;
    int automatedControlChangeDepth = 0;
    QPointer<Server_AbstractPlayer> leavingPlayer;
    TurnChange turnChange;
    QList<int> pendingSkippedSeats;
    SbaState sbaState;
    Server_TurnHooks turnHooks;
    int monarchId = -1;
    int initiativeId = -1;
    QSet<int> pendingDesignations;
    QSet<int> citysBlessingHolders;
    /// Bookkeeping `NoteCardsFor$` names: the players noted under each (`Player.NotedFor<name>`).
    QHash<QString, QSet<int>> notedPlayers;
    /// `IgnoreEffectCost$`: the permanents whose static a player paid to ignore this turn.
    QList<IgnoredEffect> ignoredEffects;
    bool endStepHandled = false;
    int handSizeHold = -1;       ///< the active player whose cleanup waits for a hand within the limit; -1 none
    int handSizeHoldLimit = -1;  ///< the limit the last HAND_SIZE_EXCEEDED named
    int cleanupTriggerHold = -1; ///< the active player whose cleanup waits for an offered trigger to be dealt with
    QList<EndStepDuty> endStepDuties;
    QList<EndStepDuty> departedUnearths;
    QList<PassedMoment> passedMoments; ///< of the whole game, oldest first (a few each turn)
    int nextMomentId = 0;
    int effectsNextMoment = 0; ///< the first moment whose sweep has not reached the lasting Effects yet
    int controlNextMoment = 0; ///< the same for control changes, which end last in a change of turn
    int offeredPhasesThisTurn = 0;
    /// ECHO: per player, the game timestamps of their previous and their most recent upkeep start (prev, last). A card
    /// whose control stamp is later than `prev` came under its controller's control since the upkeep before this
    /// one, which is when its echo falls due. Undone with the rest of the turn state.
    QHash<int, QPair<quint64, quint64>> upkeepMarks;
    int tokenBatch = 1;
    void advanceTokenBatchIfUsed(const QList<TriggerEvent> &pending)
    {
        for (const TriggerEvent &event : pending) {
            if (event.kind == rules::TriggerSpec::Event::Entered && event.token && event.tokenBatch == tokenBatch) {
                ++tokenBatch;
                return;
            }
        }
    }
    QHash<QString, int> stateTriggerLatches;
    int stateTriggerResolvesSeen = 0;
    QHash<int, quint32> phaseStops;
    int stopsNotifiedThisTurn = 0;
    int heldHopPhase = -1;
    int heldHopEpoch = -1;
    int autoDrawTurn = -1;         ///< the turn number whose draw step the server already drew (or skipped) for
    bool beginChainHeld = false;   ///< the held hop was the begin chain's own (not a prompt in manual play)
    bool turnStartPending = false; ///< a turn began since the last command ended; NEXT_TURN runs the begin chain
    std::shared_ptr<CombatAdvance> combatAdvance;
    QList<std::pair<int, int>> untapHolds;
    bool openingHandOffered = false;           ///< The pre-pregame-over offers were made
    QSet<int> keptPlayers;                     ///< Players who kept their opening hand
    QHash<int, QSet<int>> keptHandCardIds;     ///< Card ids each player held in hand when they kept; card id -> hand
    QList<std::pair<int, int>> openingHandAsk; ///< (owner, card) still to be asked about; card -1 is a hand exile owed
    QList<int> optionalUntapAsk;               ///< Held permanents of the active player still to be asked about
    QList<PendingExtraTurn> extraTurnQueue;
    /// CR 722: who will control a player's next turn, by the controlled player. The latest effect wins.
    struct TurnControl
    {
        int controllerId = -1;
        int serial = 0;          ///< tells undo whether this effect's entry is still the one waiting
        bool combatOnly = false; ///< `Combat$ True`: control starts at begin combat and ends with the combat phase
        bool operator==(const TurnControl &other) const
        {
            return controllerId == other.controllerId && serial == other.serial && combatOnly == other.combatOnly;
        }
    };
    QHash<int, TurnControl> pendingTurnControls;
    int nextTurnControlSerial = 1;
    int turnControlledId = -1; ///< the active player while another player controls this turn
    int turnControllerId = -1;
    bool turnControlCombatOnly = false; ///< the control in progress covers only the combat phase
    QMap<int, int> turnsToSkip;
    int lastRegularTurnPlayer = -1;
    bool startingExtraTurn = false;
    bool currentTurnIsExtra = false; ///< the turn in progress was added by an extra-turn effect
    bool startingExtraTurnSkipUntap = false;
    std::optional<EffectStatic> startingExtraTurnDelayed;
    QList<ExtraPhaseEntry> extraPhaseQueue;
    int nextExtraPhaseId = 1;
    bool extraPhasesDirty = false;
    bool mainTwoEndedThisTurn = false; ///< the postcombat main phase has been left this turn (reset on turn change)
    std::function<void()> startingExtraPhase;
    QList<PhaseSkipEntry> phaseSkips;
    int nextPhaseSkipId = 1;

    int takeExtraPhaseRedirect(Server_Game &game, int fromPhase, int intendedPhase, ExtraPhaseRedirect &redirect);

    /// Copies the match-scoped members from @p previous into this fresh RulesState, so resetRulesForNewGame() resets
    /// every other field (including any added later) by construction (#4649).
    void preserveMatchScoped(RulesState &previous)
    {
        gapRecorderPtr = std::move(previous.gapRecorderPtr);
        gapFlushDeadline = previous.gapFlushDeadline;
        nextResolveRecordId = previous.nextResolveRecordId;
        nextPromptId = previous.nextPromptId;
        nextSpliceOfferId = previous.nextSpliceOfferId;
        lastCombatSerial = previous.lastCombatSerial;
        commandSerial = previous.commandSerial;
        turnHistoryEpoch = previous.turnHistoryEpoch;
        nextMomentId = previous.nextMomentId;
        nextEffectId = previous.nextEffectId;
        nextTimestamp = previous.nextTimestamp;
        nextChoiceSequence = previous.nextChoiceSequence;
        nextControlEffectId = previous.nextControlEffectId;
        nextTurnControlSerial = previous.nextTurnControlSerial;
        nextExtraPhaseId = previous.nextExtraPhaseId;
        nextPhaseSkipId = previous.nextPhaseSkipId;
        phaseStops = std::move(previous.phaseStops);
        turnHooks = std::move(previous.turnHooks);
    }
};

#endif