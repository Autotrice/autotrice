#ifndef SERVER_CANT_TARGET_H
#define SERVER_CANT_TARGET_H

#include <QList>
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

/// SEARCH-RESTRICT: what the live statics say about one library search.
struct SearchRestriction
{
    const Server_Card *cantSearch = nullptr; ///< a source forbidding the search; null when it is allowed
    const Server_Card *topOnly = nullptr;    ///< a source limiting it to the top `topOnlyCount` cards
    int topOnlyCount = 0;
};

/// The restrictions on @p searching looking through @p owner's library for a spell or ability @p causeControllerId
/// controls.
SearchRestriction librarySearchRestriction(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const Server_Player *searching,
                                           const Server_Player *owner,
                                           int causeControllerId);

/// MUST-TARGET: one `Mode$ MustTarget` static that binds @p caster's targets for the spell or ability @p targeting.
struct MustTargetRule
{
    rules::ValidSelector selector;
    const Server_Card *host = nullptr;
    int controllerId = -1;
};

/// The `Mode$ MustTarget` statics on face-up permanents that bind @p caster choosing targets for @p targeting (a spell
/// on the stack, or the token of an activated ability). Empty with automation off or nothing bound.
QList<MustTargetRule> mustTargetRules(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const Server_Player *caster,
                                      const Server_Card *targeting);

/// Whether @p card (a battlefield permanent) is what @p rule demands. False when it can't be told.
bool mustTargetMatches(const rules::CardScriptLibrary &library, const MustTargetRule &rule, const Server_Card *card);

} // namespace serverrules

#endif
