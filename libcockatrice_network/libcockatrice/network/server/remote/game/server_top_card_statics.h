#ifndef COCKATRICE_SERVER_TOP_CARD_STATICS_H
#define COCKATRICE_SERVER_TOP_CARD_STATICS_H

#include <libcockatrice/rules/valid_selector.h>

class Server_Game;
class Server_Player;
class GameEventStorage;

namespace rules
{
class CardScriptLibrary;
}

namespace serverrules
{

/**
 * MAYLOOKAT-TOPLIB: derives each library's static top-card properties from the MayLookAt statics in play
 * (rules::LookTopStatic) and tells the table when the effective "always reveal / always look at top card" changes.
 *
 * Nothing is stored beyond the derived flags on Server_CardZone, which are recomputed from the board after every
 * command, so an undo, a zone change or a reconnect needs nothing of its own. The player's own setting is kept apart
 * and still works; the effective value is either. With automation off every derived flag is false.
 *
 * @p resend: re-announce the effective value of every library a static holds (after a manual zone-properties
 * command, whose own event carries only the player's setting).
 */
void applyTopCardStatics(Server_Game *game, GameEventStorage &ges, bool resend = false);

/**
 * TOP-CARD-GATE: whether the top card of @p player's library matches @p selector (TopCardOfLibraryIs$). No when the
 * library is empty (there is no top card), Unknown when the top card is face down (its types are hidden) or the
 * selector can't be decided.
 */
rules::Match topCardOfLibraryMatches(const rules::CardScriptLibrary &library,
                                     const Server_Player *player,
                                     const rules::ValidSelector &selector);

} // namespace serverrules

#endif
