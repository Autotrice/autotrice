#ifndef SERVER_EXILE_LINKS_H
#define SERVER_EXILE_LINKS_H

#include <memory>

class GameEventStorage;
class PlannedEffect;
class Server_Card;
class Server_Game;
struct EffectStatic;

/// CHANGEZONE-DURATION: cards exiled with `Duration$ UntilHostLeavesPlay` (an O-Ring). The link is an EffectStatic
/// entry marked exileLink (server_effect_statics.h); this is the other half.
namespace exilelinks
{

/// Whether the permanent that exiled the card of @p link is still on a battlefield, as the same object.
bool hostStays(const Server_Game *game, const EffectStatic &link);

/// Returns every linked card whose host has left every battlefield to the battlefield under its owner's control, as a
/// new object, in one undoable record (a "state-based action" record, like the zero-toughness moves). Offers the
/// returned cards' enter triggers. Does nothing unless the game automates card effects. Called after each command.
void returnOrphaned(Server_Game *game, GameEventStorage &ges);

/// R1b: a planned step that, once @p card has reached exile, links it to @p host so it returns when the host leaves the
/// battlefield (the same link a targeted exile makes). Skipped at execute time when the card is not in exile or the
/// host has left; its undo drops the link. Used by every move that carries `Duration$ UntilHostLeavesPlay`.
/// MELD (#2067): once a melded permanent has left the battlefield, moves the other half it was melded with out of
/// exile to the zone the melded permanent went to (CR 712.4c), in one undoable record (its undo puts the half back in
/// exile but does not restore the link). Does nothing unless the game
/// automates card effects. Called after each command, next to returnOrphaned.
void followMelded(Server_Game *game, GameEventStorage &ges);

std::shared_ptr<PlannedEffect> makeLink(Server_Game *game, Server_Card *host, Server_Card *card);

} // namespace exilelinks

#endif
