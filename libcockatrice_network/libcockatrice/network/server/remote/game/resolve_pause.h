#ifndef SERVER_RESOLVE_PAUSE_H
#define SERVER_RESOLVE_PAUSE_H

#include "server_card.h"
#include "server_card_effects.h"
#include "server_prompt.h"
#include "server_saga.h"
#include "server_trigger_offers.h"

#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/response.pb.h>

class Command_DealCombatDamage;
class GameEventStorage;
class Server_AbstractParticipant;
class Server_Game;

/// F1-6: a resolve that ran its first part and stopped to ask one player for its last Discard or Sacrifice, based on
/// the board the first part left (CR 608.2c). Unlike every other PendingResolve the board HAS changed while the
/// question is open, so each way out goes through finishPausedResolve().
namespace resolvepause
{

struct PausedResolve
{
    /// The undo unit of the whole resolve: the first part's steps, then the pick's.
    ResolveRecord record;
    bool discard = true; ///< a Discard; otherwise a Sacrifice
    int pickerId = -1;   ///< who chooses, from their own hand or battlefield
    int amount = 1;
    QString valid;                                  ///< DiscardValid$ / SacValid$, empty for any card
    QPointer<Server_Card> source;                   ///< the permanent an ability came from, for "other" selectors
    QList<QPair<QPointer<Server_Card>, int>> dealt; ///< damage the first part marked (undo takes it off again)
    QList<TriggerEvent> damageEvents;               ///< what the resolve offers last, held until it has finished
    QList<TriggerEvent> heldTriggers;               ///< what the first part triggered, held likewise (CR 603.3)
    HeldSagas heldSagas;                            ///< the Saga chapters the first part reached, held likewise
    bool held = false;                              ///< heldTriggers was filled
    bool redirected = false;                        ///< the pick failed because a replacement redirects the discard
    bool undone = false;                            ///< undoPausedResolve took the first part back
    bool finished = false;
    /// F2-7: set when the question is asked before combat damage is dealt: the command to run again with the answers.
    /// Nothing has changed yet, so every other way out of the question has nothing to finish or take back.
    std::shared_ptr<const Command_DealCombatDamage> combatDeal;
};

/// Asks the question of @p pending (its paused state, ids and deadline are set; this fills in the rest). With nothing
/// to choose between, the pick is made and the resolve finished at once.
void askPausedPick(Server_Game *game, PendingResolve pending, GameEventStorage &ges);

/// The player's answer, checked against the board as it is now. One that no longer fits counts as no answer.
Response::ResponseCode
answerPausedPick(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);

/// The only way out of a paused resolve. @p reason is an Event_PromptClosed::Reason. ANSWERED: the spell leaves the
/// stack. Anything else: what ran stays, and so does the spell, to be finished by hand. Either way the record is
/// pushed as one undo unit and the held triggers are offered, once: to the players still in the game (CR 800.4a).
/// After undoPausedResolve(), or once the game is over, there is nothing to keep: what was held is dropped.
void finishPausedResolve(Server_Game *game,
                         const PendingResolve &pending,
                         int reason,
                         const QString &why,
                         GameEventStorage &ges);

/// Undo while the question is open: takes the first part back, drops what it triggered and closes the question; the
/// spell never left the stack. Returns why it can't (a hand move got in the way), with everything as it was, the
/// question included, or an empty string.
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

/// Keeps the first part's trigger events until the resolve has finished.
void holdTriggers(Server_Game *game);

} // namespace resolvepause

#endif
