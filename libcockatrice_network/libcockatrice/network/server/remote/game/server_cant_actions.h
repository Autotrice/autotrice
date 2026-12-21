#ifndef SERVER_CANT_ACTIONS_H
#define SERVER_CANT_ACTIONS_H

#include <QString>

class Server_Card;
class Server_Player;

/**
 * CANT-ACTION: the `CantDraw`, `CantSacrifice`, `CantPutCounter`, `IgnoreLegendRule` and `DrawFromBottom` statics
 * (rules::CantDrawStatic and kin) read from the live board on every call. Nothing is stored, so there is nothing to
 * clear on a zone change, undo or reconnect, and a restriction ends when its source leaves. Every answer is permissive
 * with automation off, and a static whose selector or condition can't be answered restricts nothing.
 */
namespace serverrules
{

/// The most cards @p player may draw this turn, or -1 when no static limits them. A CantDraw without DrawLimit$ is 0.
int drawLimit(const Server_Player *player);

/// True while @p player draws from the bottom of their library (a DrawFromBottom static names them).
bool drawsFromBottom(const Server_Player *player);

/// True while @p card can't be sacrificed: for a cost (@p forCost) or by an effect.
bool canSacrifice(const Server_Card *card, bool forCost);

/// True while a counter of @p counterType (any server spelling) may be put on @p card.
bool canPutCounter(const Server_Card *card, const QString &counterType);

/// True while @p player may get a counter named @p counterName (poison, energy, ...).
bool canPutPlayerCounter(const Server_Player *player, const QString &counterName);

/// True while the legend rule applies to @p card: no IgnoreLegendRule static covers it.
bool legendRuleApplies(const Server_Card *card);

} // namespace serverrules

#endif
