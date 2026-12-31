#ifndef SERVER_ENTER_COPY_H
#define SERVER_ENTER_COPY_H

#include "server_enter_event.h"
#include "server_prompt.h"
#include "server_trigger_offers.h"

#include <QList>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;
struct ResolveUndoStep;

/**
 * S4-2: the questions permanents ask as they enter the battlefield (what to copy, what to devour, which color or type,
 * pay life or reveal a card or enter tapped), one queue for the game.
 *
 * - The card has already moved. Its Entered event is held here until the question is settled, so its enters triggers
 *   (its own and other cards') are offered once, for what it has become.
 * - One question is open at a time. Those of cards that entered together are asked the active player's first, then in
 *   turn order, and in the order they arrived for one player (CR 616.1); a later batch waits for an earlier one. What
 *   can be chosen is worked out when the question opens.
 * - A question that closes without an answer (cancelled, timed out, superseded, stale, its player left) has a fixed
 *   outcome: "pay life" and "reveal" enter tapped, an optional copy or devour is declined, and a mandatory choice is
 *   left to the players with a notice. The card has entered either way.
 * - A card that leaves before its answer is not asked about; its Entered event is offered as it was. One taken back by
 *   an undo is forgotten, as it never entered.
 */
namespace gamestate
{
struct RulesAccess;
}

class EnterPromptQueue
{
    friend struct gamestate::RulesAccess; // game_state_rules.cpp: undo snapshots copy and compare the queue
public:
    /// Takes the Entered event of @p card out of the running command and waits to ask about it, carrying its
    /// EnterPlan (CR 616.1f). Does nothing for a card that did not enter in this command.
    void holdPlan(Server_Game *game,
                  Server_Card *card,
                  const EnterPlan &plan,
                  const std::optional<PendingResolve> &tapQuestion = std::nullopt,
                  bool promptFresh = false);
    /// Takes the Entered event of @p card out of the running command and waits to ask about it. @p tapQuestion is the
    /// pay-life or reveal question; without one, what the card's script asks as it enters is asked. Does nothing for a
    /// card that did not enter in this command.
    void hold(Server_Game *game, Server_Card *card, const std::optional<PendingResolve> &tapQuestion = std::nullopt);
    /// T8-511: @p card was just turned face up and its script asks something as it turns up (a morph form, an attach,
    /// a copy). Holds the question; returns true when one was held, so the caller leaves the TurnFaceUp event to the
    /// queue (it is offered once the answer is settled). False when the card asks nothing: the caller notes the event
    /// as usual.
    bool holdTurnUp(Server_Game *game, Server_Card *card, bool paid);
    /// #4783: @p card has just turned to the other face, by any way but an effect's own SetState. Holds what that face
    /// says happens as it transforms (effecthandlers::planTransformLines); true when there is some, and the queue then
    /// notes the Transformed event once it is settled.
    bool holdTransform(Server_Game *game, Server_Card *card);
    /// #4783: the answer to a question a held transform asked. False when @p promptId is not such a question.
    bool answerTransform(int promptId, const QStringList &keys);
    /// T8-511: true while a question asked as @p card turns face up (or transforms) is open or waiting. The state
    /// checks wait for the answer (a 0/0 that is about to become a copy, an Aura about to attach).
    bool hasPendingTurnUp(const Server_Card *card) const;
    /// Finishes the entry of every card whose question is settled, then asks the next one if no prompt is open.
    void advance(Server_Game *game, GameEventStorage &ges);
    /// The open prompt @p pending was closed. Unless it was answered, its fixed outcome happens here.
    void closed(Server_Game *game, const PendingResolve &pending, bool answered, GameEventStorage &ges);
    /// Updates the queued entry's EnterPlan right before closePrompt(ANSWERED) completes the prompt.
    void onCopyAnswered(int promptId, bool copied, bool intoPlayTapped);
    void onPromptAnswered(int promptId);
    void onTapUnlessAnswered(int promptId, bool paidOrRevealed);
    /// Remembers that the entry was put into its owner's graveyard instead of entering (a sacrifice not paid), so
    /// its held Entered event is not offered.
    void markNotEntered(int promptId);
    /// The card the enter question @p pending is about, while it is still the object that entered; else nullptr.
    Server_Card *cardOf(const Server_Game *game, const PendingResolve &pending) const;
    /// Forgets the cards that an undo has just taken off the battlefield.
    void dropUndone(const Server_Game *game);
    /// Remembers a plan whose copy/choice/devour evaluation already refused during copiesOnly so applyEnterReplacements
    /// does not refuse it a second time or mark etbReplacementApplied.
    void noteRefusedPlan(const EnterPlan &plan);
    std::optional<EnterPlan> takeRefusedPlan(const Server_Card *card, int zoneChanges);
    void clearRefusedPlans();
    void clear()
    {
        entries.clear();
        refusedPlans.clear();
        turnUps.clear();
    }

private:
    struct Entry
    {
        TriggerEvent event;                        ///< the held Entered event; its subject is the card
        EnterPlan plan;                            ///< CR 616.1f state across re-evaluation passes
        std::optional<PendingResolve> tapQuestion; ///< unset or cached next prompt
        bool promptFresh = false;
        int batch = 0;               ///< cards that entered together share it
        int promptId = 0;            ///< the open prompt, 0 while waiting
        bool settled = false;        ///< answered, fallen back, or nothing left to ask
        bool promptAnswered = false; ///< at least one prompt for this entry has already closed
        bool neverEntered = false;   ///< the entry went to the graveyard instead (a sacrifice not paid)
        int originRecord = 0;        ///< the resolve that put it there (Server_Game::getCommandResolveDepth), or 0
        int cardAnswerRecord = 0;    ///< latest ResolveRecord pushed by Copy/Choose/Devour/PayLife on this entry
        int recordsAtAnswer = 0;     ///< Server_Game::getResolveDepth right before closed() ran on the last prompt
    };

    /// T8-511: a permanent turned face up whose "as it turns up" question is waiting.
    struct TurnUpEntry
    {
        QPointer<QObject> card;
        int zoneChanges = 0; ///< the card is still the object that turned up
        int playerId = 0;
        int promptId = 0;
        bool paid = false; ///< turned up by the paid morph/disguise action (the trigger's cause is its controller)
        bool settled = false;
        bool answered = false;
        /// #4783: it transformed instead: into @ref face, whose lines are planned with the answers given so far.
        bool transform = false;
        QString face;
        QList<QStringList> answers;
    };

    static Server_Card *presentCard(const Server_Game *game, const Entry &entry);
    static Server_Card *presentTurnUpCard(const Server_Game *game, const TurnUpEntry &entry);
    int indexOfPrompt(int promptId) const;
    int indexOfTurnUp(int promptId) const;
    int nextToAsk(const Server_Game *game) const;
    bool reEvaluateNextPrompt(Server_Game *game, Entry &entry, GameEventStorage &ges);
    /// Opens the question of @p entry, or settles the entry when there is nothing (left) to ask.
    void ask(Server_Game *game, Entry &entry, GameEventStorage &ges);
    void finishEntry(Server_Game *game, Entry &entry, GameEventStorage &ges);
    /// T8-511: asks or finishes the waiting turn-up questions, once no enter question is open.
    void advanceTurnUps(Server_Game *game, GameEventStorage &ges);
    void askTurnUp(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges);
    /// #4783: runs what happens as the permanent transforms, or opens the next question it asks.
    void runTransform(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges);
    void finishTurnUp(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges);

    QList<Entry> entries;
    QList<TurnUpEntry> turnUps;
    QList<EnterPlan> refusedPlans;
    int lastBatch = 0;
    int finishingBatch = 0; ///< a question that comes up while a card finishes entering belongs to its batch
    bool advancing = false;
};

/// Taps @p card, which enters tapped, and says so. Nothing for a card that is tapped already.
void enterTapped(Server_Player *controller, Server_Card *card, GameEventStorage &ges);

/// CR 616.1c/616.1e prompt builders shared with EnterBatch (settled is set when the ability is resolved/exhausted;
/// refused is set when the server refused to automate the replacement and left it manual).
/// Value of the CountExpr the copy line's CheckSVar$ names (nullopt when the server can't evaluate it); only call for a
/// readable spec with a checkSvar.
std::optional<int> evaluateEtbCopyGate(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       Server_Player *controller,
                                       Server_Card *card,
                                       const rules::CardFace &face,
                                       const rules::EtbCopySpec &spec);
std::optional<PendingResolve> evaluateEtbCopyPrompt(Server_Game *game,
                                                    const rules::CardScriptLibrary &library,
                                                    Server_Player *controller,
                                                    Server_Card *card,
                                                    GameEventStorage &ges,
                                                    bool &settled,
                                                    bool &refused);
/// t8-638: the most life @p controller may pay as @p card enters: the life they may pay, capped by the card's XMax$.
/// std::nullopt when that cap can't be read from the board.
std::optional<int> asEntersLifeCeiling(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       Server_Player *controller,
                                       Server_Card *card,
                                       const rules::CardFace &face,
                                       const rules::EtbChooseSpec &spec);
/// "As this enters, sacrifice all <selector>": the other matching permanents of @p controller leave; undo steps and
/// the city's blessing go into @p record.
void sacrificeAllAsEntering(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const rules::EtbChooseSpec &spec,
                            Server_Player *controller,
                            Server_Card *card,
                            ResolveRecord &record,
                            GameEventStorage &ges);

/// The permanents (or cards in a graveyard, `ChoiceZone$ Graveyard`) that @p entering could enter as a copy of. The
/// cards in @p notThereYet are not in that zone for this choice: they enter with it or are leaving (CR 614.12). @p blocked: the choice names, or may name, one
/// that the server can't copy.
QList<Server_Card *> enterCopyCandidates(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const rules::EtbCopySpec &spec,
                                         Server_Player *controller,
                                         const Server_Card *entering,
                                         const QSet<const Server_Card *> &notThereYet,
                                         bool &blocked);
/// What the enter-as-a-copy question adds when @p blocked: that the list is not complete.
QString enterCopyLeftOutText(bool blocked);

/// "As this enters, flip a coin": flips and applies the form the coin picks. False when that form can't be read.
bool enterAsFlippedForm(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const rules::CardFace &face,
                        const rules::EtbChooseSpec &spec,
                        Server_Player *controller,
                        Server_Card *card,
                        QList<ResolveUndoStep> &undoSteps,
                        GameEventStorage &ges);
/// Why a choice is refused when another line of the card keeps its whole entry manual.
inline const QString kVetoedChoice = QStringLiteral("other enter lines of the card are not automated");

/// Asks what a permanent chooses as it enters. A choice that can't be asked is @p refused with a notice.
std::optional<PendingResolve> evaluateEtbChoicePrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused);
/// The graveyard cards an "as this enters, exile a card from your graveyard" line may take; nullopt when the server
/// can't tell whether one of them qualifies.
std::optional<QList<Server_Card *>> enterExileCandidates(const rules::CardScriptLibrary &library,
                                                         const rules::EtbChooseSpec &spec,
                                                         Server_Player *controller);
/// Exiles @p chosen (null: nothing qualified) from the graveyard and makes it what @p card remembers. The undo steps
/// are appended to @p steps.
void exileAsEntered(Server_Game *game,
                    Server_Player *controller,
                    Server_Card *card,
                    Server_Card *chosen,
                    GameEventStorage &ges,
                    QList<ResolveUndoStep> &steps);
/// Amplify: the cards in @p controller's hand that share a creature type with the permanent @p entering describes (a
/// changeling shares every type), except @p excluded: a card entering at the same time can't be revealed (CR 702.38a).
/// Read through the card facts, never the subtype text.
QList<Server_Card *> handCardsToReveal(const rules::CardScriptLibrary &library,
                                       const QString &selectorText,
                                       Server_Player *controller,
                                       const rules::CardFacts &entering,
                                       const QSet<const Server_Card *> &excluded);
std::optional<PendingResolve> evaluateEtbDevourPrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused);
/// T6: the sacrifice-or-graveyard question (Lotus Vale family): pick up to N permanents to sacrifice; the card stays
/// only if N were sacrificed, else it goes to its owner's graveyard.
std::optional<PendingResolve> evaluateEtbPayBeforePrompt(Server_Game *game,
                                                         const rules::CardScriptLibrary &library,
                                                         Server_Player *controller,
                                                         Server_Card *card,
                                                         GameEventStorage &ges,
                                                         bool &settled,
                                                         bool &refused);
std::optional<PendingResolve> evaluateEtbBackupPrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused);

/**
 * Cards that enter the battlefield "as a copy" (ETB-COPY): `K:ETBReplacement:Copy:<SVar>[:Optional]` with a plain
 * `DB$ Clone | Choices$ <selector>` SVar (rules::EtbCopySpec). Generic: no card name is looked at.
 *
 * After a command that moved cards onto a battlefield (a hand move, or a resolve that put one there) the controller of
 * each such card, tokens included, is asked, with a PICK_CARDS prompt (min 0 when the replacement is optional), which
 * permanent to copy. Several questions wait in the EnterPromptQueue.
 * The answer makes the card a copy (Server_Card::copyOf, the COPY-S1b code), with the exceptions the replacement lists
 * (AddTypes, AddKeywords, SetPower/SetToughness: ETB-CLONE-MODS, CR 707.9), before its enters triggers are offered and
 * before the state-based pass trusts its power and toughness, so a printed 0/0 shows the copied P/T. The copy is one
 * undo unit (a ResolveRecord with no spell). After becoming a copy or entering back-face-up, EnterBatch /
 * EnterPromptQueue re-evaluates CR 616.1e replacements (Choice, Devour, ETB tapped/untapped, ETB counters, prepared,
 * Saga lore) against the updated profile (CR 616.1f) while tracking usedLines so each replacement applies at most once
 * (CR 614.5).
 *
 * Stays manual, with a RESOLVE_REFUSED notice giving the reason: a variant the parser can't read (mandatory with a
 * zone, Duration, a name or ability change, a sub-ability, a choice outside the battlefield), or a permanent the server
 * can't copy (a token, a copy, face down, no script) among the choices. Nothing here runs in a game with automation
 * off.
 */

/// Puts each card that entered the battlefield during the command being processed and has something to ask (a copy, a
/// devour, a choice) into the game's EnterPromptQueue. Call after the move and before applyEnterReplacements and
/// offerTriggers.
void offerEnterCopies(Server_Game *game, GameEventStorage &ges);

/// Applies the answer to an enter-copy prompt (@p pending.enterCopy): @p keys is empty when the player declined.
Response::ResponseCode
answerEnterCopy(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);

#endif
