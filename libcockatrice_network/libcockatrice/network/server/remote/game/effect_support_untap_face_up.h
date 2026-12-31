#ifndef SERVER_EFFECT_SUPPORT_UNTAP_FACE_UP_H
#define SERVER_EFFECT_SUPPORT_UNTAP_FACE_UP_H

#include <QList>
#include <QString>
#include <optional>
#include <utility>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Untap and turn-face-up replacements: CantHappen lines, untap restrictions and the counters a turn-face-up puts.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// True when a battlefield bare `Event$ Untap | Layer$ CantHappen` line holds @p card tapped against an untap effect.
bool untapEffectBlocked(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *card,
                        const Server_Player *cardController);

/// True when a battlefield `Event$ TurnFaceUp | Layer$ CantHappen` line (Karlov Watchdog, Unable to Scream) keeps
/// @p card from being turned face up by @p cardController.
bool turnFaceUpBlocked(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       const Server_AbstractPlayer *cardController);

/// Why turning @p card face up by @p controller is refused right now: a `Layer$ CantHappen` line keeps it down, or
/// the counters its turn-face-up line would put on it can't be read. Empty when the turn-up can be automated.
QString turnFaceUpRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          Server_Player *controller);

/// The counters a `Event$ TurnFaceUp | ValidCard$ Card.Self` line puts on @p card as it is turned face up, read
/// against the board (a computed amount and the counter doublers). std::nullopt when such a line's amount can't be
/// read; an empty list when the face has none.
std::optional<QList<std::pair<QString, int>>> turnFaceUpCounters(Server_Game *game,
                                                                 const rules::CardScriptLibrary &library,
                                                                 Server_Card *card,
                                                                 Server_Player *controller);

/// Puts @p counters on @p card (once per type) and returns those that were put: a counter line the server can't apply
/// leaves its kind to the players, with a notice. undoTurnFaceUpCounters takes the returned ones off again.
QList<std::pair<QString, int>> applyTurnFaceUpCounters(GameEventStorage &ges,
                                                       Server_Player *controller,
                                                       Server_CardZone *table,
                                                       Server_Card *card,
                                                       const QList<std::pair<QString, int>> &counters);
void undoTurnFaceUpCounters(GameEventStorage &ges,
                            int playerId,
                            Server_CardZone *table,
                            Server_Card *card,
                            const QList<std::pair<QString, int>> &counters);

/// REPL-UNTAP: the tapped permanents (player id, card id) of @p activePlayerId that a face-up permanent's supported
/// `Event$ Untap | Layer$ CantHappen` line (rules::ReplacementSpec::UntapPrevention) keeps from untapping in that
/// player's untap step. Empty with card effects off.
QList<std::pair<int, int>>
untapRestrictedCards(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId);

/// REPL-UNTAP-COUNTER: a tapped permanent of the active player that a supported
/// `Event$ Untap | ReplaceWith$ <DB$ RemoveCounter | Defined$ ReplacedCard>` line (printed or granted;
/// rules::ReplacementSpec::UntapCounterRemoval) takes counters off in the untap step instead of untapping it.
struct UntapCounterTake
{
    int cardId = -1;
    QString counterType;
    int amount = 0; ///< 0: every counter of that kind
    bool untapIfRemoved = false;
};
/// The permanents (of @p activePlayerId's table) whose untap such a line replaces. Empty with card effects off.
QList<UntapCounterTake>
untapCounterTakes(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_UNTAP_FACE_UP_H
