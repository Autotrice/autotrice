#ifndef SERVER_ETB_COUNTERS_H
#define SERVER_ETB_COUNTERS_H

#include <QList>
#include <QSet>
#include <QString>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;
struct ResolveRecord;
struct ResolveUndoStep;
class Server_CardZone;

namespace rules
{
struct CardFace;
struct TokenAppearance;
class CardScriptLibrary;
} // namespace rules

/**
 * "Enters with N counters" (ETB-COUNTERS): the card's `K:etbCounter:TYPE:COUNT[:CONDITION]` keywords
 * (rules::EtbCounter). Called from Server_Game::applyEnterReplacements for a card that just entered the battlefield
 * by any path, so the counters are on it before its enters triggers are offered (a replacement, not a trigger).
 * COUNT and a `CheckSVar$` condition are evaluated with the existing CountExpr; a value the server can't know (a
 * manual cast has no recorded X or kicker count) puts no counters on and leaves them to the players. Applied once
 * per entry; the counters leave with the card (Server_Card::resetState), which is also how an undo takes them back.
 */
/**
 * The permanents that enter the battlefield together with @p card, itself included (CR 614.12): what the command being
 * processed has put there, and, when one of them waits or waited for an answer before entering, its whole batch. None
 * of them changes how another enters, and none can be copied or sacrificed by another's enters replacement.
 */
QSet<const Server_Card *> enteringWith(const Server_Game *game, const Server_Card *card);

/**
 * Compleated (CR 702.150a): how many loyalty counters @p card, cast with Phyrexian mana paid with life, enters with
 * fewer: 2 for each. 0 for a copy or token, one paid with mana, or a manual cast. It lowers the number it enters with,
 * so it comes off before the counter replacements (CR 614.1c).
 */
[[nodiscard]] int compleatedLoyaltyReduction(const Server_Card *card, const rules::CardFace &face);

/**
 * @p enteringSet is enteringWith(@p card): amounts do not count them and their counter lines do not apply. @p undoSteps
 * records everything the enter changes. A caller that records the counters, tap and prepared state some other way
 * passes @p buffUndoSteps instead: only the base power and toughness buff of an "as it enters, roll dice" line lands
 * there (it has no other record), so nothing else is recorded twice.
 */
void applyEtbCounters(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      Server_Player *controller,
                      Server_Card *card,
                      const rules::CardFace &face,
                      GameEventStorage &ges,
                      const QSet<const Server_Card *> &enteringSet,
                      QList<ResolveUndoStep> *undoSteps = nullptr,
                      QList<ResolveUndoStep> *buffUndoSteps = nullptr);

/**
 * Whether @p card, a planeswalker or battle that entered without being cast, is known to enter with no loyalty at all:
 * its loyalty is an X that is 0 (CR 107.3m), or is 0 with "enters with" lines that all come to 0. False when the server
 * can't work it out and leaves the counters to the players.
 */
[[nodiscard]] bool entersWithNoLoyalty(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       Server_Player *controller,
                                       Server_Card *card);

/**
 * Between two parts of one resolve: gives what the earlier part put onto the battlefield its enters replacements now,
 * so the next part sees the tapped state and counters it entered with (CR 608.2c, 614.1c). Those cards are then one
 * batch: what enters later sees them as already there (enteringWith). The enters triggers still wait for the end of the
 * command. @p settled counts the entered cards already dealt with. Nothing happens while one of the others has a choice
 * to make as it enters (a clone, Devour, a land that asks for life): all of it then waits for the end of the command.
 */
void settleEarlierEntries(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int &settled,
                          GameEventStorage &ges);

/**
 * BACKUP (CR 702.165): puts the @p count +1/+1 counters of the Backup keyword on @p target, through the counter
 * replacements (Hardened Scales and kin), and records each change for undo in @p record (the CardCounter step names
 * the target, so undo takes back exactly what the answer did). @p source is the Backup creature; the counters are put
 * by @p controller. Called when the Backup question is answered (server_enter_copy.cpp).
 */
void applyBackupCounters(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Player *controller,
                         Server_Card *source,
                         Server_Card *target,
                         int count,
                         GameEventStorage &ges,
                         ResolveRecord &record);

namespace effecthandlers
{
/// B7: creates @p count tokens of @p script, looking like @p look, on @p table (@p owner's battlefield), each in the
/// next free grid column of its row, and returns them. All of them are recorded as one CreateTokens step in
/// @p undoSteps when given (none when no token was made), the step the resolver undoes by removing them. @p color and
/// @p pt override the look's when not empty (a token whose size the effect sets). Nothing happens for @p count <= 0
/// or without a table.
QList<Server_Card *> createTokens(GameEventStorage &ges,
                                  Server_Player *owner,
                                  Server_CardZone *table,
                                  const rules::TokenAppearance &look,
                                  const QString &script,
                                  int count,
                                  QList<ResolveUndoStep> *undoSteps = nullptr,
                                  const QString &pt = QString());
} // namespace effecthandlers

#endif
