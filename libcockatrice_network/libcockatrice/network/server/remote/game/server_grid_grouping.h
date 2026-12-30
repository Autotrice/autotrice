#ifndef SERVER_GRID_GROUPING_H
#define SERVER_GRID_GROUPING_H

#include <QString>

class Server_Card;
class Server_CardZone;
class Server_Game;

namespace serverrules
{

/// Picks the battlefield grid column for an automatically placed card or token (`x == -1` or `y == kAutoTableRow`).
/// When automation is off or no card script library is loaded, falls back to stock same-name column stacking.
/// With automation on:
/// - Creatures and other non-land permanents only stack with identical tokens (`destroyOnZoneChange == true`).
/// - Non-creature lands stack only with lands that share the same effective tap-mana color signature (projected onto
///   the controller's non-empty commander color identity when intersecting), or identical token copies if non-mana.
/// Face-down cards and cards with attachments never stack.
int autoGridColumn(Server_Game *game,
                   const Server_CardZone *targetZone,
                   Server_Card *card,
                   int y,
                   bool faceDown,
                   bool dontStack,
                   const QString &activeFaceOverride = QString());

} // namespace serverrules

#endif
