#ifndef SERVER_RESOLVE_PAUSE_H
#define SERVER_RESOLVE_PAUSE_H

#include "effects/late_link.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_prompt.h"
#include "server_saga.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <memory>
#include <optional>

class Command_DealCombatDamage;
class GameEventStorage;
class Server_AbstractParticipant;
class Server_Game;
namespace gamestate
{
struct GameStateDelta;
}

/// Level 3 resolve pause (docs/forge-rules.md, "Resolve pause"): a resolve that runs an earlier part, leaves the
/// spell on the stack and holds the triggers that part made (CR 603.3b), asks subsequent decisions against the live
/// board (or skips/evaluates conditional Scry/Surveil/picks when reached), and finishes all executed segments inside
/// one ResolveRecord. One prompt question is open at a time, so every exit goes through finishPausedResolve().
namespace resolvepause
{

/// Value snapshot of a targeted card or player across a pause (never a raw pointer).
struct SavedTarget
{
    int playerId = -1;
    int controllerId = -1;
    int ownerId = -1;
    QString zone;
    int cardId = -1;
};

/// Value snapshot of a card across a pause by player, zone and card id (never a raw pointer).
struct SavedCardRef
{
    int playerId = -1;
    QString zone;
    int cardId = -1;
};

/// Serialized RememberedCards carried across pause segments by card/player id.
struct SavedRemembered
{
    QList<SavedCardRef> cards;
    std::optional<int> amount;
    bool produced = false;
    int highestDiscarded = -1;
    bool cleared = false; // F3-4: a `ClearRemembered$ True` Cleanup ran earlier in this chain
    QList<SavedCardRef> movedFromLibrary;
    bool revealed = false;
    QList<SavedCardRef> chosen;
    bool chosenProduced = false;
    QList<SavedCardRef> imprinted;
    bool imprintedProduced = false;
    QList<int> pendingTokenGroups;
    QList<int> pendingImprintGroups;
    QHash<int, QList<SavedCardRef>> tokenGroups;
    std::optional<bool> chosenRight;
    std::optional<bool> chosenEvenOdd;
    std::optional<int> chosenNumber;
    QList<int> playerIds;         ///< the remembered players
    bool playersProduced = false; ///< an earlier link remembered players, even if none
    QMap<QString, QString> svars; ///< EXCESS-DAMAGE: computed SVars (ExcessSVar$) the later links read
};

struct SavedDamagedCard
{
    int controllerId = -1;
    int cardId = -1;
};

/// Continuation state for multi-pick, trailing Scry/Surveil, and post-pause chain links inside one ResolveRecord.
struct PauseResumeState
{
    QString faceName;
    rules::CardFace face;
    int choiceFaceIndex = 0;
    QString choiceAlternateMode;
    int sourcePlayerId = -1;
    QString sourceZone;
    int sourceCardId = -1;
    QList<rules::ScriptAbility> links;
    QList<rules::ScriptAbility> gates;
    int nextLinkIndex = 0;
    QList<QStringList> segmentAnswers;
    QHash<int, QList<SavedTarget>> linkTargets;
    QList<SavedTarget> latestTargets;
    QList<SavedTarget> parentTargets;
    QList<SavedTarget> chainTargets; ///< every target the chain chose, for `Defined$ Targeted` after a pause
    int targetedControllerId = -1;
    int targetedOwnerId = -1;
    int chosenPlayerId = -1;
    bool playerWasChosen = false;
    bool choiceResolvedToNoOp = false;
    bool fizzled = false;
    bool conditionLapsed = false;
    int supportedEffects = 0;
    bool handChangedByOther = false;
    QString handChangedBy;
    QString boardChangedBy;
    bool nonDrawStepPlanned = false;
    int nextTokenGroup = 0;
    bool spellSelfExile = false;
    rules::ZoneMoveSpec exileCounters;
    bool wardOffer = false;
    SavedCardRef wardedSpell;
    bool auraSpell = false;
    bool charmModeChosen = false;
    bool spellAscends = false;
    int readAheadChapter = 0;
    bool chapterResolvedNoted = false;
    std::optional<int> resolutionNumber; ///< which resolution of the ability this turn it is, for the resumed part
    int resolvedLimitPlayerId = -1;
    QString resolvedLimitZone;
    int resolvedLimitCardId = -1;
    int resolvedLimitKey = 0;
    SavedRemembered remembered;
    /// SPLICE: the SVars of the cards spliced onto the spell, under their final (per-card) names, so a spliced link
    /// after a pause still reads its own amounts.
    QMap<QString, QString> splicedSvars;
    QList<SavedDamagedCard> damagedOrder;
    /// t8-818a: the roll, question and random-charm counters of the plan, so a later Repeat pass expanded after a pause
    /// reads its own roll, not an earlier pass's.
    int rollsPlanned = 0;
    int offersPlanned = 0;
    int randomCharmsPlanned = 0;
    /// review-G6-L3: which of the links the plan expands late (by index into links).
    QList<resolvesegment::LateLink> lateLinks;
};

/// The reverse delta of the paused resolve so far, held with its cards in the snapshot registry until the pause ends.
struct PausedDeltaHold
{
    QPointer<Server_Game> game;
    std::shared_ptr<const gamestate::GameStateDelta> delta;
    ~PausedDeltaHold();
};

struct PausedResolve
{
    /// The undo unit of the whole resolve: all executed segments' steps in order.
    ResolveRecord record;
    /// The delta from record.beforeCapture to the state as the question opened (no prompt in it yet), held while the
    /// question waits: undo while waiting reconciles against this instead of the state after its undo steps.
    std::shared_ptr<PausedDeltaHold> pausedDelta;
    /// The reverse delta of the resolve's segments before the current record.beforeCapture: another player's command
    /// while the question waits is its own work, so the resolve's capture is rebased past it and this keeps the
    /// earlier segments for the final push.
    std::shared_ptr<const gamestate::GameStateDelta> committedDelta;
    bool discard = true; ///< a Discard; otherwise a Sacrifice (or check pauseApi when set)
    int pickerId = -1;   ///< who answers the current question
    int amount = 1;
    QString valid;                                  ///< DiscardValid$ / SacValid$, empty for any card
    QString pauseApi;                               ///< "Discard", "Sacrifice", "Scry", "Surveil"
    QString pauseNoun;                              ///< lowercase description for partial-resolve notices
    QPointer<Server_Card> source;                   ///< the permanent an ability came from, for "other" selectors
    QList<QPair<QPointer<Server_Card>, int>> dealt; ///< damage marked by executed segments (undo takes it off again)
    /// Creatures an executed segment dealt Deathtouch damage to: the lethal check after the pause still sees them.
    QList<QPointer<Server_Card>> deathtouchDealt;
    QList<TriggerEvent> damageEvents; ///< what the resolve offers last, held until it has finished
    QList<TriggerEvent> heldTriggers; ///< what earlier segments triggered, held likewise (CR 603.3b)
    HeldSagas heldSagas;              ///< the Saga chapters earlier segments reached, held likewise
    bool held = false;                ///< heldTriggers was filled for the current paused command
    bool redirected = false;          ///< the pick failed because a replacement redirects the discard
    bool undone = false;              ///< undoPausedResolve took the executed segments back
    bool finished = false;
    /// F2-7: set when the question is asked before combat damage is dealt: the command to run again with the answers.
    /// Nothing has changed yet, so every other way out has nothing to finish or take back.
    std::shared_ptr<const Command_DealCombatDamage> combatDeal;
    /// Level 3 continuation state stored as value/ID snapshots; always cleared by finishPausedResolve().
    std::shared_ptr<PauseResumeState> resume;
};

/// Plans/validates (when @p planOnly is true) or executes (when false) the resumed segment starting at
/// paused.resume->nextLinkIndex. Implemented in server_card_effects.cpp.
QString resumeSegment(Server_Game *game,
                      const PendingResolve &pending,
                      PausedResolve &paused,
                      const QList<QStringList> &answers,
                      PromptCursor &cursor,
                      GameEventStorage &ges,
                      bool planOnly,
                      bool &stillPaused);

/// Moves a resolved paused spell off its caster's stack according to replacements / self-exile / flashback /
/// adventure / buyback. Implemented in server_card_effects.cpp.
void finishSpellOffStack(Server_Game *game, const PendingResolve &pending, GameEventStorage &ges);

/// Takes a token this same resolve made out of its undo record when sacrificed in a later step.
bool forgetOwnToken(QList<ResolveUndoStep> &steps, int controllerId, int cardId);

/// Removes prior ResolveUndoStep::Damage entries for a card that left via LeaveBattlefield with dealt damage deducted.
void erasePriorDamageSteps(QList<ResolveUndoStep> &steps, int playerId, int cardId);

/// Asks the question of @p pending (its paused state, ids and deadline are set; this fills in the rest). With nothing
/// to choose between, the resolve finishes or continues through remaining links in the same command.
void askPausedPick(Server_Game *game, PendingResolve pending, GameEventStorage &ges);

/// The player's answer, checked against the board as it is now. One that no longer fits counts as no answer.
Response::ResponseCode
answerPausedPick(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);

/// The only way out of a paused resolve. @p reason is an Event_PromptClosed::Reason. ANSWERED: the spell leaves the
/// stack. Anything else: what ran stays, and so does the spell, to be finished by hand. Either way the record is
/// pushed as one undo unit, resume is cleared, and the held triggers are offered once to live players (CR 800.4a).
void finishPausedResolve(Server_Game *game,
                         const PendingResolve &pending,
                         int reason,
                         const QString &why,
                         GameEventStorage &ges);

/// Undo while the question is open: takes the executed segments back, drops what they triggered and closes the
/// question; the spell never left the stack. Returns why it can't (a hand move got in the way), with everything as it
/// was, the question included, or an empty string.
QString undoPausedResolve(Server_Game *game, GameEventStorage &ges);

/// Call before @p participant is taken out of the game (leaving, kicked). Server_Game::closePrompt no longer finds a
/// caster who is out, so a paused resolve of theirs, or one waiting for them, is ended while they are still in.
void playerLeaving(Server_Game *game, Server_AbstractParticipant *participant);

/// Closes the question when the game it belongs to is over.
void closeIfGameEnded(Server_Game *game, GameEventStorage &ges);

/// True while a paused resolve waits for its answer.
bool isPaused(const Server_Game *game);

/// True in the command that paused, until holdTriggers(): only what that command caused waits. Hand moves made while
/// the question is open offer their triggers and run their state-based checks at once.
bool justPaused(const Server_Game *game);

/// Keeps the paused command's trigger events until the resolve has finished.
void holdTriggers(Server_Game *game);

} // namespace resolvepause

#endif
