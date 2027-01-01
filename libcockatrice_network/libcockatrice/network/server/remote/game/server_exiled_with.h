#ifndef SERVER_EXILED_WITH_H
#define SERVER_EXILED_WITH_H

#include <QList>
#include <QSet>
#include <QString>
#include <optional>

class Server_Card;
class Server_Game;
struct EffectStatic;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
} // namespace rules

/// EXILED-WITH (CR 607.2a): "exiled with this" means what the linked ability printed on the same card exiled. A record
/// names that card (EffectStatic::exiledByCard) next to the permanent, and everything that reads the records asks here,
/// so a permanent that is or was a copy keeps what each card's abilities exiled apart.
///
/// Which card an ability belongs to:
/// - the card its text is printed on, whatever the permanent is a copy of by now. Every face of a card (double-faced,
///   meld, split) counts as that one card;
/// - a token with a script of its own: that script;
/// - a granted ability: the card that granted it, not the permanent that has it (CR 607.5);
/// - a merged permanent: for a trigger the component it is printed on; for its other text the one component that reads
///   what it exiled. With several of those the server can't tell, and the step stays manual;
/// - a melded permanent: the card whose ability melded it, whose script holds the melded face.
/// A record or a reader whose card isn't known (empty) matches as if there were only one card.
namespace serverrules
{

/// The card @p face is printed on, named by its script's front face; empty when no card has it (a token's face).
QString linkedCardOf(const rules::CardScriptLibrary &library, const rules::CardFace *face);

/// The card the text @p host shows is printed on. No value: @p host is merged and the server can't tell.
std::optional<QString> linkedCardOf(const rules::CardScriptLibrary &library, const Server_Card *host);

/// The card the ability @p spell of @p host is printed on, read the way the resolver finds its line. A spell, or no
/// stack object at all, is @p host's own text.
std::optional<QString>
linkedCardOfAbility(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Card *host);

/// Who asks for the exiled-with records: the object (CR 400.7) and the card its ability is printed on.
struct ExiledWithReader
{
    quintptr hostSerial = 0;           ///< the host's never-reused serial, also once it is deleted
    const Server_Card *host = nullptr; ///< compared only when a record has no serial
    int hostId = -1;
    int hostChanges = -1;  ///< the host's zone-change count; -1: unknown, compare the id
    bool byIdOnly = false; ///< a delayed trigger: its maker may be a spell copy that is gone, so its id stands for it
    /// The card the reading ability is printed on. Empty: not known. No value: the server can't tell.
    std::optional<QString> card = QString();
};

/// The reader for the ability @p spell of @p host (see linkedCardOfAbility). @p library may be null.
ExiledWithReader exiledWithReaderOfAbility(Server_Game *game,
                                           const rules::CardScriptLibrary *library,
                                           const Server_Card *spell,
                                           const Server_Card *host);

/// The reader for text of @p host that is not on the stack: a static on @p face (null: the face it shows). While
/// @p host is off the battlefield it stands for the last object it was that exiled a card.
ExiledWithReader exiledWithReaderOfText(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Card *host,
                                        const rules::CardFace *face);

/// The one test of whether @p entry is an exiled-with record @p reader reads.
bool readsExiledWithRecord(const ExiledWithReader &reader, const EffectStatic &entry);

/// The cards @p reader reads that are still in exile, oldest record first. @p recorded is set to whether there is any
/// record, also one of a token that ceased to exist or of a card that has left.
QList<Server_Card *> exiledWithCards(Server_Game *game, const ExiledWithReader &reader, bool *recorded = nullptr);

/// The cards exiled with @p host that its static on @p face reads (null: the face it shows). Empty when nothing was
/// recorded: the caller must know whether the host's own exiles are recorded before reading a No out of it. No value:
/// the server can't tell which card's exiles they are.
std::optional<QSet<const Server_Card *>> exiledWithHost(Server_Game *game,
                                                        const rules::CardScriptLibrary &library,
                                                        const Server_Card *host,
                                                        const rules::CardFace *face = nullptr);

} // namespace serverrules

#endif
