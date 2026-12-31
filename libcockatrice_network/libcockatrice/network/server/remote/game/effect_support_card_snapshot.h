#ifndef SERVER_EFFECT_SUPPORT_CARD_SNAPSHOT_H
#define SERVER_EFFECT_SUPPORT_CARD_SNAPSHOT_H

#include "server_card_effects.h"

#include <QList>
#include <QString>
#include <libcockatrice/protocol/pb/response.pb.h>

class GameEventStorage;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;

/**
 * Moving cards, finding owners and option keys, and snapshotting and restoring a card's state for undo.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// Finds the owner of @p permanent on @p battlefield and checks that it can go to one of the owner's
/// zones. Returns the reason it can't, or an empty string.
QString findOwner(Server_Game *game, const Server_Card *permanent, Server_Player *battlefield, Server_Player *&owner);
/// Moves permanents of @p owner from @p holder's battlefield straight to @p owner's zone @p destination. They must not
/// pass through their owner's battlefield: their leaves and dies triggers belong to @p holder, who last controlled them
/// (CR 603.10a). The owner makes the move, so what only they may see is sent to them. Returns the move's answer.
Response::ResponseCode leaveBattlefield(GameEventStorage &ges,
                                        Server_Player *holder,
                                        Server_Player *owner,
                                        const QList<Server_Card *> &cards,
                                        const QString &destination,
                                        int x);

/// The owner of @p card (the "Owner: name" annotation of a card that changed hands), else @p battlefield; null when the
/// annotation names nobody in the game. Unlike findOwner it refuses nothing: "your" in a duration reads it.
Server_Player *cardOwner(Server_Game *game, const Server_Card *card, Server_Player *battlefield);

/// Moves @p cards from @p from to @p to (position @p x) through the ordinary move primitive. A non-empty
/// @p activeFace is the face the cards enter the battlefield (or stack) showing; it is ignored for other zones.
/// Returns the move's answer. One missing card stops the whole list (RespNameNotFound), so check it for a list whose
/// cards something else may have moved.
Response::ResponseCode moveCards(GameEventStorage &ges,
                                 Server_Player *mover,
                                 Server_CardZone *from,
                                 const QList<Server_Card *> &cards,
                                 Server_CardZone *to,
                                 int x,
                                 const QString &activeFace = QString());

/// The card with @p id in @p zone, searched by id (a library addresses its cards by position, not id). Null when
/// @p zone is null, @p id is negative or no card has it.
[[nodiscard]] Server_Card *cardInZone(const Server_CardZone *zone, int id);

/// The key of a prompt option that stands for @p card: "p<player>c<card id>", with the player whose zone holds it. Card
/// ids are only unique per player, so a prompt that can list several players' cards must not key them by id alone.
[[nodiscard]] QString cardOptionKey(const Server_Card *card);

/// The card a @ref cardOptionKey names in its player's @p zoneName zone; null when it is no such key or the card has
/// left that zone.
[[nodiscard]] Server_Card *cardOfOptionKey(Server_Game *game, const QString &key, const QString &zoneName);

/// CHANGEZONE-V3: where a card put in a library at @p destinationX (0 top, -1 bottom, n from the top) sits now, in a
/// library of @p size cards (the position clamps to the last card when the library was short).
inline int libraryIndexOf(int destinationX, int size)
{
    return destinationX == -1 ? size - 1 : qMin(qMax(0, destinationX), size - 1);
}

/// The card's state before a resolve moves it, for undo.
ResolveSnapshotCard snapshotCard(const Server_Card *card,
                                 int controllerId,
                                 int ownerId,
                                 const QString &destinationZone = {},
                                 int destinationX = 0);

/// Puts the state in @p snap back on @p card, which undo has just returned to @p zoneName of @p owner.
void restoreCardState(Server_Player *owner,
                      const QString &zoneName,
                      Server_Card *card,
                      const ResolveSnapshotCard &snap,
                      GameEventStorage &ges);

/// The shared last act of the undo of a move: @p card has just moved back into @p origin, where it had id @p fromId
/// before the move. A move can give the card a new id (a face-down move between zones, or a move to another
/// player's zone), and then the undo can too; restoring @p fromId keeps earlier undo entries, redo and clients
/// pointing at the card. Marks the game for a final resync when the id changed.
void restoreMovedCardId(Server_Game *game, Server_Card *card, const Server_CardZone *origin, int fromId);

/// Makes a token again from its snapshot (undo of a token that left). Returns it, or nullptr.
Server_Card *
recreateToken(Server_Player *owner, const QString &zoneName, const ResolveSnapshotCard &snap, GameEventStorage &ges);

/// IMPRINT-TOKENS: `ImprintTokens$ True` on a Token or CopyPermanent link. The @p tokens a CreateTokens step made
/// join @p source's imprinted set, as Forge's TokenEffectBase does (`host.addImprintedCard`): a set is never cleared
/// here, only by the script's own `Cleanup | ClearImprinted$`. Only a source on the battlefield holds them. Writes the
/// undo keys the CreateTokens undo reads into @p undoStep, so undoing the step takes the tokens off again and puts the
/// earlier set back. Does nothing when no token is added.
void imprintMadeTokens(Server_Card *source, const QList<Server_Card *> &tokens, ResolveUndoStep &undoStep);

/// Forge's name for one of our zones, for matching `Origin$` / `Destination$`; empty when there is none.
QString forgeZone(const QString &zone);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_CARD_SNAPSHOT_H
