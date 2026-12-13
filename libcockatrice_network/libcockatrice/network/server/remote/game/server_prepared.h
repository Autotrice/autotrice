#ifndef SERVER_PREPARED_H
#define SERVER_PREPARED_H

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;

namespace rules
{
class CardScriptLibrary;
}

/// PREPARED-1/2 (CR 723.2a): whether @p card is a permanent with a prepare spell. A copy has its copied card's
/// (723.2b); a token made from a script, a face-down permanent and a card the library does not know have none.
bool hasPrepareSpell(const rules::CardScriptLibrary *library, const Server_Card *card);

#endif
