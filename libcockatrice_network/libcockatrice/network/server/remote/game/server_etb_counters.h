#ifndef SERVER_ETB_COUNTERS_H
#define SERVER_ETB_COUNTERS_H

#include <QSet>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
struct CardFace;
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
void applyEtbCounters(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      Server_Player *controller,
                      Server_Card *card,
                      const rules::CardFace &face,
                      GameEventStorage &ges,
                      const QSet<const Server_Card *> &enteringSet = {});

#endif
