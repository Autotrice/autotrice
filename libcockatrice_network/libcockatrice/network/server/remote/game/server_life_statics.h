#ifndef SERVER_LIFE_STATICS_H
#define SERVER_LIFE_STATICS_H

class Server_Player;

namespace serverrules
{

/// False while a permanent's or an Effect's `CantGainLife` / `CantChangeLife` static covers @p player. Always true
/// with card effect automation off.
bool canGainLife(const Server_Player *player);
/// The same for `CantLoseLife` / `CantChangeLife`.
bool canLoseLife(const Server_Player *player);
/// False while a `CantPayLife` static covers @p player: life may not be paid, even though it could go down.
bool canPayLife(const Server_Player *player);
/// The life @p player may pay as a cost: none while their life total can't go down or can't be paid (CR 119.4, 119.8).
int payableLife(const Server_Player *player);

} // namespace serverrules

#endif
