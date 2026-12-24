#ifndef SERVER_EXILE_BY_H
#define SERVER_EXILE_BY_H

#include <QString>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;

/// EXILED-BY: which permanent holds a card in exile. The link is an EffectStatic entry marked exileLink (exiled "until
/// <source> leaves the battlefield") or exiledWith (Hideaway, Imprint: "exiled with <source>"); this tells clients.
namespace exileby
{

struct Link
{
    int playerId = -1; ///< the controller of the holding permanent
    int cardId = -1;   ///< the holding permanent's id on that battlefield
    bool untilLeaves = false;
};

/// The permanent on a battlefield that holds @p card, which must be in exile, or nothing: it has no link, or its host
/// has left the battlefield (or is a new object since). Does nothing unless the game automates card effects.
std::optional<Link> linkOf(Server_Game *game, const Server_Card *card);

/// The AttrExiledBy value for @p link ("<player id>:<card id>:<0|1>"; empty for none).
QString attrValue(const std::optional<Link> &link);

/// Sends AttrExiledBy for every card in exile whose link differs from what clients were last told (set, or cleared
/// because the permanent left the battlefield). Run from Server_Game::recomputeStatics. Nothing is sent when nothing
/// changed.
void sync(Server_Game *game, GameEventStorage &ges);

} // namespace exileby

#endif
