#ifndef COCKATRICE_COPY_ORIGIN_H
#define COCKATRICE_COPY_ORIGIN_H

#include "copy_origin_ptr.h"
#include "server_card.h"

#include <QList>
#include <QString>
#include <memory>

class GameEventStorage;
class Server_Player;
struct ResolveUndoStep;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
struct CardFacts;
struct CopySpec;
} // namespace rules

/// The copiable values of one object as they were when it was read (CR 707.2): the face it showed as modified by the
/// copy effects already on it. Every path that copies a permanent takes this value, never a name, so a token's script
/// and a copy's exceptions can't get lost on the way. It points at no card: it still answers after the object left
/// (CR 608.2h).
struct CopyOrigin
{
    QString name;                  ///< what players call it (for the "Copy of:" note)
    QString copyOf;                ///< what the copy's Server_Card::copyOf holds: its card or token face name
    CardRulesState::CopyMods mods; ///< the exceptions it has as a copy, and a token's script and face
    QString providerId;            ///< the printing, for a token copy
    QString color;                 ///< the token frame's colours, for a token copy
    QString blocked;               ///< a record only: why the object can't be copied; the other fields are then empty
    bool operator==(const CopyOrigin &) const = default;
};

namespace effecthandlers
{

/// Reads the copiable values of @p card into @p out: a permanent (a token and a copy too), or a card in a graveyard,
/// exile or a library. Returns why the server can't, or an empty string: face down, prototyped, merged, no script.
QString copyOriginOf(const rules::CardScriptLibrary &library, const Server_Card *card, CopyOrigin &out);
/// The same for a record that outlives the card, never null: `blocked` says why it can't be read.
CopyOriginPtr recordCopyOrigin(const rules::CardScriptLibrary &library, const Server_Card *card);
/// For a permanent that takes one of its own forms ("as this enters, it becomes your choice of ..."): itself, with the
/// exceptions it already has as a copy.
CopyOrigin ownCopyOrigin(const rules::CardScriptLibrary &library, const Server_Card *card);

/// The copy exceptions @p spec asks for (CR 707.9).
CardRulesState::CopyMods copyExceptionsOf(const rules::CopySpec &spec);
/// @p facts of a copied card as a copy with @p mods has them.
void applyCopyExceptions(rules::CardFacts &facts, const CardRulesState::CopyMods &mods);

/// Makes @p card, on @p controller's battlefield, a copy of @p origin and appends the undo step (a card entering or
/// turning face up as a copy). @p exceptions are the copying effect's own, on top of those of @p origin (CR 707.9).
void applyCloneCopy(Server_Card *card,
                    Server_Player *controller,
                    const CopyOrigin &origin,
                    GameEventStorage &ges,
                    QList<ResolveUndoStep> &undoSteps,
                    const rules::CopySpec *exceptions = nullptr);

} // namespace effecthandlers

namespace serverrules
{
/// The face a copy of @p origin has, or null when the library has no script for it.
const rules::CardFace *faceOfCopyOrigin(const rules::CardScriptLibrary &library, const CopyOrigin &origin);
} // namespace serverrules

#endif
