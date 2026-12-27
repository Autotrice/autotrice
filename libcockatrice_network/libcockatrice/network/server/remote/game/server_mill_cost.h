#ifndef SERVER_MILL_COST_H
#define SERVER_MILL_COST_H

#include <QList>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;
namespace rules
{
class CardScriptLibrary;
struct Cost;
struct CostPart;
} // namespace rules

/// `Mill<N>` as a cost (CR 118.3, 701.17): the one reader, checker and payer the activation check, CostPayer and the
/// mana-ability path share, in the style of payableLife / canSacrifice / canDiscard.
namespace serverrules
{

/// A fixed `Mill<N>` part (N >= 1), the only shape any path pays.
bool isMillCostPart(const rules::CostPart &part);

/// The fixed `Mill<N>` parts of @p cost added up. A `Mill<X>` part is not counted (no path pays it).
int millCostOf(const rules::Cost &cost);

/// The cards @p player could mill for a cost: the size of their library (0 without one).
int millableCards(const Server_Player *player);

/// The permanent whose replacement would stop or redirect (CR 614) milling the top @p amount cards of @p player's
/// library into their graveyard, or nullptr when they all go there. Reads at most the cards the library holds.
const Server_Card *
millCostChanger(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *player, int amount);

/// Pays `Mill<amount>`: the top @p amount cards of @p player's library go, one at a time, to their graveyard.
/// Returns the ids of the cards milled, in order, for the caller's ResolveUndoStep::Mill (empty when none moved).
QList<int> millForCost(Server_Player *player, GameEventStorage &ges, int amount);

} // namespace serverrules

#endif
