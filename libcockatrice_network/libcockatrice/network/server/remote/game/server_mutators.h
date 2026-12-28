#ifndef SERVER_MUTATORS_H
#define SERVER_MUTATORS_H

#include <QList>
#include <QString>
#include <libcockatrice/protocol/pb/response.pb.h>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Player;
class CardToMove;
struct ResolveUndoStep;

/**
 * The authoritative mutators (MUTATION-HOOKS): every change to a card's tapped state, zone, counters or damage, and
 * to a player's life, goes through one of these. Each one applies the same primitive the caller used before, so the
 * events a client sees are unchanged, and adds the three cross-cutting duties in one place:
 *
 * - Triggers: "becomes tapped/untapped" is raised here, once, and only when the game automates card effects and the
 *   card really changed. A manual change in a game with automation off emits no trigger, offer or notice.
 * - Replacements: the primitive underneath is where replacement effects hook in (they run before the mutation is
 *   reached, in the effect resolvers); the mutators never apply one a caller did not already apply.
 * - Undo: a mutator never starts its own undo entry. A caller that is inside an effect passes that effect's step
 *   list (`undo`), and the step is appended there, so one effect stays one undo unit. Callers with their own
 *   bookkeeping pass nothing.
 */
namespace mutators
{

/// Taps or untaps a permanent on its owner's battlefield. When @p raiseTrigger is set, a real change of a face-up
/// card raises Taps/Untaps, but only in a game that automates card effects. Returns whether the state changed.
bool setCardTapped(Server_AbstractPlayer *player,
                   GameEventStorage &ges,
                   Server_Card *card,
                   bool tapped,
                   bool raiseTrigger,
                   ResolveUndoStep *undo = nullptr);

/// The same by card id on @p player's battlefield; false when there is no such card.
bool setCardTapped(Server_AbstractPlayer *player,
                   GameEventStorage &ges,
                   int cardId,
                   bool tapped,
                   bool raiseTrigger,
                   ResolveUndoStep *undo = nullptr);

/// Moves cards between zones (see Server_AbstractPlayer::moveCard, which this forwards to).
Response::ResponseCode moveCard(Server_AbstractPlayer *player,
                                GameEventStorage &ges,
                                Server_CardZone *startzone,
                                const QList<const CardToMove *> &cards,
                                Server_CardZone *targetzone,
                                int xCoord,
                                int yCoord,
                                bool fixFreeSpaces = true,
                                bool undoingDraw = false,
                                bool isReversed = false);

/// Sets a permanent's counter to @p value (an id, with the type name when it has one). Queues the client event.
/// Returns whether the counter changed. @p undo, when given, gets a CardCounter step for the change. A rise on a
/// battlefield permanent notes a CounterAddedOnce trigger event (automation on) unless @p raiseTrigger is false
/// (counters copied onto a clone are not "put" on it).
bool setCardCounter(GameEventStorage &ges,
                    int ownerId,
                    Server_CardZone *zone,
                    Server_Card *card,
                    int counterId,
                    const QString &type,
                    int value,
                    ResolveUndoStep *undo = nullptr,
                    bool raiseTrigger = true);

/// The same for the counter named @p type (a counter the card has no id for yet is refused: returns false).
bool setCardCounterByType(GameEventStorage &ges,
                          int ownerId,
                          Server_CardZone *zone,
                          Server_Card *card,
                          const QString &type,
                          int value,
                          ResolveUndoStep *undo = nullptr,
                          bool raiseTrigger = true);

/// Sets the damage marked on a permanent on @p player's battlefield. Returns the response of the attribute change.
Response::ResponseCode setCardDamage(Server_AbstractPlayer *player,
                                     GameEventStorage &ges,
                                     int cardId,
                                     int value,
                                     ResolveUndoStep *undo = nullptr);

/// Changes a player's life by @p delta (negative loses life); @p undoSteps, when given, gets the Life step and any
/// Draw steps a gain replaced by drawing (Nefarious Lich) produced. @p isDamage says the loss is damage, which
/// `LifeReduced` lines that name `IsDamage$ True` replace (S5c).
void changeLife(Server_Player *player,
                GameEventStorage &ges,
                int delta,
                QList<ResolveUndoStep> *undoSteps = nullptr,
                bool isDamage = false);

} // namespace mutators

#endif
