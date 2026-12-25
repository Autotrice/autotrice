#ifndef SERVER_CANT_TARGET_H
#define SERVER_CANT_TARGET_H

#include <QString>
#include <libcockatrice/rules/valid_selector.h>

class Server_Game;
class Server_Card;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
}

/**
 * CANT-TARGET: the `Mode$ CantTarget` statics (rules::CantTargetStatic) read from the live board on every targeting
 * check. Nothing is stored, so nothing to clear on a zone change, undo or reconnect, and a restriction ends the moment
 * its static's source leaves the battlefield. Answers empty with automation off; a static whose selector, condition or
 * source can't be answered restricts nothing.
 */
namespace serverrules
{

/// Why the spell or ability @p targeting (put on the stack by @p caster) may not target @p card, which sits in
/// @p card's own zone; empty when no static forbids it. @p targeting null means unknown: nothing is refused.
QString cantTargetCardRefusal(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Player *caster,
                              const Server_Card *targeting,
                              const Server_Card *card);

/// IGNORE-PROTECTION: whether an Effect's `Mode$ IgnoreHexproof` (@p hexproof) or `IgnoreShroud` static lets @p caster
/// target @p card, or @p player when @p card is null, as though it didn't have that keyword.
bool ignoresTargetProtection(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const Server_Player *caster,
                             const Server_Card *card,
                             const Server_Player *player,
                             bool hexproof);

/// PLAYER-PROTECTION: whether a permanent's static or a resolved effect gives @p player protection from a quality
/// @p source, controlled by @p sourceControllerId, has. No when the player has no such protection; Unknown when the
/// source is missing or its colours can't be told. Protection from everything is read by the callers themselves.
rules::Match playerProtectedFrom(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Player *player,
                                 const Server_Card *source,
                                 int sourceControllerId);

/// The same for a targeted @p player.
QString cantTargetPlayerRefusal(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Player *caster,
                                const Server_Card *targeting,
                                const Server_Player *player);

} // namespace serverrules

#endif
