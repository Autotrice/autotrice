#ifndef COCKATRICE_SERVER_CONTROL_STATICS_H
#define COCKATRICE_SERVER_CONTROL_STATICS_H

class Server_Game;
class GameEventStorage;

namespace rules
{
class CardScriptLibrary;
}

/**
 * `S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You` (Control Magic and its kin).
 * Run from recomputeStatics. When such a static starts to apply to a permanent (the aura attaches, or its controller
 * changes) the permanent moves to the static controller's battlefield; when it stops (aura gone, detached) the
 * permanent returns to whoever held it before, unless a player has since moved it by hand.
 *
 * It acts on transitions only: what it has applied is kept in a game property (source, target, their zone-change
 * counts, the controller and the holder before). A manual move of the target after the take changes its id, so the
 * record no longer matches, nothing is re-stolen and nothing is returned. The record is server-only, so reconnecting
 * clients need nothing of it, and undo works through recomputeStatics: the aura leaving ends the record and returns the
 * card.
 */
void syncControlStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges);

#endif
