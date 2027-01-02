#ifndef SERVER_PT_STATICS_H
#define SERVER_PT_STATICS_H

#include <QSet>

class GameEventStorage;
class Server_Card;
class Server_Game;

namespace rules
{
class CardScriptLibrary;
}

/**
 * Computes power and toughness from additive `S:Mode$ Continuous` statics (docs/forge-rules.md, build
 * order step 6): a creature's base plus the bonuses of every static on the battlefield that affects it.
 * Changed values are sent as ordinary Event_SetCardAttr events on @p ges, so clients see the same events
 * as for a manual edit.
 *
 * A card stays manual, with its P/T untouched, when a player has edited its P/T, it is face down, it has
 * no integer base, or a static the server can't evaluate might affect it.
 *
 * When @p uncertain is given it is filled with the serials (Server_Card::getSerial()) of cards whose P/T the server
 * could not fully work out: those left with a stale or printed number because a static or characteristic-defining
 * ability could not be evaluated. Cards a player set by hand are not in it (they are the player's statement).
 */
void recomputePtStatics(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        QSet<quintptr> *uncertain = nullptr,
                        bool controlSynced = false);

#endif
