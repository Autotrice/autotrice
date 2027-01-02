#ifndef SERVER_RULES_SUPPORT_H
#define SERVER_RULES_SUPPORT_H

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>
#include <optional>

class GameEventStorage;
class CombatState;
class Server_Card;
class Server_Arrow;
struct VanishedTarget;
class Server_ArrowTarget;
class Server_CardZone;
struct DepartedEventCard;
struct EffectStatic;
class Server_Game;
class Server_Player;
struct CombatBlockSnapshot;
struct TriggerEvent;
struct ZoneBatchCard;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
struct CardScript;
struct ScriptAbility;
struct StaticCondition;
struct TriggerContext;
struct TurnHistory;
} // namespace rules

/**
 * Helpers shared by the server's card automation (server_card_effects.cpp, server_pt_statics.cpp):
 * the adapter between Server_Card and the rules library.
 */
namespace serverrules
{

/// The `Enchant:<selector>` keywords @p aura enchants by now: its printed ones, minus those an Animate removed, plus
/// those an Animate granted (the Animate buffs on @p game, then @p planned: a not-yet-applied Animate link of the same
/// resolve, whose removals carry a "-" prefix). Dropped with the buff when the Aura leaves the battlefield.
QStringList effectiveEnchantKeywords(const Server_Game *game,
                                     const Server_Card *aura,
                                     const rules::CardFace *face,
                                     const QStringList &planned = {});

/// Players still in the game: everyone who has not conceded.
QList<Server_Player *> livePlayers(Server_Game *game);
/// The same for a const game (no board-eval cache is read). The players stay mutable: the game only hands out
/// pointers.
QList<Server_Player *> livePlayers(const Server_Game *game);

/// Players still in the game other than @p player (CR 800.4a: a player who has left is no longer an opponent).
QList<Server_Player *> liveOpponents(Server_Game *game, const Server_Player *player);

/// Whether no player still in the game has more life than @p player (CR 800.4a: a player who has left is not counted;
/// a tie for the most still counts as having the most).
bool hasMostLife(const Server_Game *game, const Server_Player *player);

/// PHASING: false for a phased-out permanent, which the rules treat as though it does not exist. True for every other
/// card, in any zone. Automation code tests this on a card it reaches by an arrow, a stored id or a pointer, and
/// enumerates the battlefield through permanentsOf.
bool exists(const Server_Card *card);

/// On the battlefield and not phased out: a phased-out permanent is treated as though it doesn't exist (CR 702.26).
bool onBattlefield(const Server_Card *card);

/// The public identity of @p card (CR 708.2): its name, active face and printing, and whether it is face down and
/// therefore nameless. A face-down card has no public name, face or printing; only the hidden-information paths
/// (reveal, turn face up, the owner's own view) read the card's real face on purpose.
struct CardPublicIdentity
{
    QString name;
    QString activeFace;
    QString providerId;
    bool faceDown = false;
    bool nameless = false;
};

/// @p card's public identity. @p forceFaceDown treats it as face down even while the card is still face up (a move
/// made face down).
CardPublicIdentity publicIdentityOf(const Server_Card *card, bool forceFaceDown = false);

/// Fills a TriggerEvent subject's identity fields through publicIdentityOf.
void applyPublicIdentity(TriggerEvent &event, const Server_Card *card, bool forceFaceDown = false);

/// Fills a NameRef from @p src's public facts: a nameless (face-down) card contributes no name and shares no name
/// (CR 708.2), while its public mana value still counts.
void fillNameRefFromFacts(const rules::CardFacts &src, rules::CardFacts::NameRef &out);

/// Fills a ZoneBatchCard's identity fields through publicIdentityOf.
void applyPublicIdentity(ZoneBatchCard &entry, const Server_Card *card, bool forceFaceDown = false);

/// E5: the creature @p card is soulbond-paired with, or nullptr. A recorded pair still counts only while both are
/// creatures on the same player's battlefield (CR 702.95e: the pair ends when either leaves, changes controller or
/// stops being a creature). A partner whose creature-ness can't be told keeps the pair.
Server_Card *livePartnerOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// PHASING: the permanents on @p player's battlefield that exist (phased-out ones left out).
QList<Server_Card *> permanentsOf(const Server_Player *player);

/// PHASING: every card physically on @p player's battlefield, phased out or not. For protocol and manual-play code.
QList<Server_Card *> tableCardsOf(const Server_Player *player);

/// A permanent and the live player whose battlefield it is on (its controller).
struct Permanent
{
    Server_Player *controller = nullptr;
    Server_Card *card = nullptr;
};

/// Which permanents permanentsInPlay lists.
enum class Scan
{
    Existing, ///< PHASING: phased-out permanents left out (CR 702.26b: they are treated as though they don't exist)
    Physical, ///< every card physically on a battlefield, phased out or not (a source that is still the same object)
};

/// Every permanent on every live player's (not conceded) battlefield, in player order then zone order. The one place
/// that says "every permanent on the battlefield"; a conceded player's cards are gone with them.
QList<Permanent> permanentsInPlay(Server_Game *game, Scan scan = Scan::Existing);

/// ZONE-SET: the `AffectedZone$` word of a protocol zone name (table -> Battlefield, grave -> Graveyard, ...), or empty
/// for a zone no Continuous line names (sideboard).
QString affectedZoneWordOf(const QString &zoneName);

/// A script and the index of the face of it that a card is showing; face is -1 when that is ambiguous.
struct FaceChoice
{
    std::shared_ptr<const rules::CardScript> script;
    int face = -1;
    explicit operator bool() const
    {
        return script != nullptr && face >= 0;
    }
};

/// KW-FUSE: the one-face script of @p script's fused cast (both halves as one spell), kept alive for the thread; null
/// when @p script is not a split card with a usable Fuse. Its only face is named by the card's whole name ("A // B").
std::shared_ptr<const rules::CardScript> fusedScriptOf(const std::shared_ptr<const rules::CardScript> &script);
/// #4651: how many faces built from other faces (prototype, granted ability, stripped, exchanged text box) this thread
/// keeps for the libraries still alive. A library's go when it does. For tests.
std::size_t derivedFaceCountForTest();
/// The prototype face of @p printed as @p library keeps it (CR 718.3b), by the face's contents. For tests.
const rules::CardFace *prototypeFaceForTest(const rules::CardScriptLibrary &library, const rules::CardFace *printed);

/// Which face of the card's script it is: @p faceName if it names one of the script's faces, else the card's
/// active face, else the face its own name is, else the front face of a card that is not split. A split card
/// named "A // B" with no usable face name is ambiguous (face -1). With no script, no script at all.
FaceChoice chooseFace(const rules::CardScriptLibrary &library, const Server_Card *card, const QString &faceName = {});

/// SPLICE: the face of the @p index-th card spliced onto @p spell, read by the name noted when it was spliced: the
/// spell keeps that text whatever happens to the card in hand (CR 702.47).
FaceChoice splicedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *spell, int index);

/// U-MECH-MUTATE: the merged permanent's face as a one-face script: name, mana cost, colours, types, P/T and loyalty
/// from the top component; keywords (no equal repeats), abilities, triggers, statics, replacements and SVars from
/// every component in merge order. Empty (with @p reason) when a component has no script or two components use one
/// SVar name for different values. Cached for the life of the process: the script pointer is stable.
FaceChoice mergedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *host, QString *reason = nullptr);

/// U-MECH-MUTATE: why @p spell cannot be merged into @p host (a token, copy, face-down or other-face host; a copied,
/// transforming or already-merged spell; a repeated name; an SVar clash). Empty when it can be merged.
QString mergeBlock(const rules::CardScriptLibrary &library, const Server_Card *host, const Server_Card *spell);

/// U-MECH-MUTATE: whether a merged card leaves the battlefield with its host (slice 34b). False until then, and the
/// mutate cost is refused at payment so a merged card can't be lost; tests turn it on to drive payment and undo.
bool mutateLeavingSupported();
void setMutateLeavingSupportedForTest(bool supported);

/// The text box stripped and exchanged faces as @p library keeps them: one per source face (or pair), rebuilt in place
/// once a source face's contents change. For tests.
const rules::CardFace *strippedFaceForTest(const rules::CardScriptLibrary &library, const rules::CardFace *printed);
const rules::CardFace *exchangedFaceForTest(const rules::CardScriptLibrary &library,
                                            const rules::CardFace *own,
                                            const rules::CardFace *received);

/// U-MECH-MUTATE: merges @p spell into @p host, taking it out of its zone (@p over puts it on top): updates the host's
/// annotation, notes a Mutates event on it and invalidates the eval cache. False, changing nothing, when mergeBlock
/// refuses; @p reason says why.
bool mergeCardInto(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   Server_Card *host,
                   Server_Card *spell,
                   bool over,
                   QString *reason = nullptr);

/// The card's printed script face (ignoring Layer 6 ability removal), or nullptr for cards without one (most tokens)
/// or an unpicked half of a split card. Serves layers 2-5 (including Changeling/Devoid), the removal check itself,
/// Layer 1 copy sources, off-battlefield zones, and abilities already on the stack.
const rules::CardFace *printedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// Whether @p face's printed type line includes @p type (a space-separated word).
bool hasType(const rules::CardFace *face, const QString &type);

/// A creature for damage purposes: face-down, scripted with the Creature type, or a token with P/T.
bool isCreature(const rules::CardScriptLibrary &library, const Server_Card *card);

/// The loyalty and defense counters on @p card, by counter name (counters of any other name don't count): what a
/// planeswalker or a battle is tracked by (CR 704.5i, 704.5v).
int loyaltyCountersOn(const Server_Card *card);

/// The kind of counter damage to @p target takes off (CR 120.3c, 120.3h): "loyalty" for a planeswalker, "defense" for
/// a battle, empty for a creature (it is marked with damage instead). @p known is false when the types can't be read or
/// a card is both a creature and a planeswalker/battle, or both planeswalker and battle (damaged and loses counters at
/// once: left to hand).
QString damageCounterKind(const rules::CardScriptLibrary &library, const Server_Card *target, bool &known);

/// The counter damage removes from @p card (CR 120.3c, 120.3h): the one named by damageCounterKind, found by name
/// whatever other counters it carries. False for anything else (a creature, a face-down permanent) or when it has no
/// such counter, except that a lone unnamed counter (set by plain id) counts as it.
bool loyaltyCounterOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &counterId);

/// Whether @p face is a permanent card (anything but an instant or sorcery).
bool isPermanentFace(const rules::CardFace &face);

/// `NoRegen$ True` on a Destroy or DestroyAll link: the permanent is destroyed even through a shield.
bool cantRegenerate(const rules::ScriptAbility &link);

bool isIndestructible(const rules::CardScriptLibrary &library, const Server_Card *card);

int playerCounterIdByName(const Server_Player *p, const QString &name);

/// Sorts and deduplicates @p colors (layer 5 colour sets compared order-insensitively).
QStringList canonicalColors(QStringList colors);

/// The card on @p game's battlefield owned by @p playerId with @p cardId, or nullptr. A phased-out card is not on the
/// battlefield for rules purposes (CR 702.26b), so this returns nullptr for it. Protocol, undo and manual-play code
/// that needs the physical card uses the zones through tableCardsOf instead.
Server_Card *tableCard(Server_Game *game, int playerId, int cardId);

/// A script token made with `TokenTypes$ ChosenType` / `TokenColors$ ChosenColor` carries the chosen creature type in
/// its type line (@p tokenTypes, "Creature Elf") and the chosen colour letter in @p color (w/u/b/r/g). Folds both into
/// @p facts once the script's own types and colours are read: the type line replaces the types, a single colour letter
/// replaces the colours. An empty @p tokenTypes or a multi-colour/empty @p color ("m") changes nothing.
void applyTokenChosenFacts(const QString &tokenTypes, const QString &color, rules::CardFacts &facts);

/// The card's effective script face: for a face-up battlefield permanent that lost all abilities (`RemoveAllAbilities$
/// True`), returns an ability-stripped copy of `printedFaceOf` (keywords, abilities, triggers, statics, replacements
/// cleared; types, cost, P/T and SVars kept).
const rules::CardFace *faceOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// The cards @p source's stored memory holds, for a presence test, or nullopt when the memory is unknown. A permanent
/// whose memory was never written is not unknown when its script's writers are all automated: it remembers nothing.
/// A remembered card that has since left the zone it was recorded in (a spell that resolved) still counts when it was
/// cast this turn, so a `ThisTurnCast` test sees it (its cast stays on record by identity).
std::optional<QList<Server_Card *>>
storedMemoryCards(const rules::CardScriptLibrary &library, const Server_Card *source, Server_Game *game);

/// EXCHANGE-TEXT-BOX: the printed face whose text box @p card reads because of a live exchange (Exchange of Words), or
/// nullptr. faceOf returns it merged into the card's own face; the trigger watchers, which look scripts up by name,
/// watch the card as the card that face belongs to.
const rules::CardFace *swappedTextBoxFaceOf(Server_Game *game, const Server_Card *card);

/// EXCHANGE-TEXT-BOX LKI: the printed face whose text box @p card read when it left the battlefield at zone-change
/// count @p zoneChangesThen, or nullptr. The swap must have been in force then: its source still on the battlefield
/// (or the card itself) and, for a swap with no source, the partner still there.
/// @p cardKey is the card's serial (ZoneBatchCard::cardKey); @p sameEvent is the batch of the command's other leavers
/// as (serial, zone-change count) pairs; one of them counts as still there. Nothing the swap recorded is dereferenced.
const rules::CardFace *departedSwappedTextBoxFaceOf(Server_Game *game,
                                                    quintptr cardKey,
                                                    int zoneChangesThen,
                                                    const QList<std::pair<quintptr, int>> &sameEvent);

/// printedFaceOf with a live text-box exchange applied (no ability-loss stripping, so the loss walk itself may read
/// it): the face whose statics, replacements, triggers, abilities and keywords @p card has. Equal to printedFaceOf
/// when the card is not exchanged.
const rules::CardFace *textBoxFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// The script of a split card that is away from the stack and the battlefield and has no half picked, whose
/// characteristics are both halves combined (709.4); else nullptr.
std::shared_ptr<const rules::CardScript> splitAwayFromStack(const rules::CardScriptLibrary &library,
                                                            const Server_Card *card);

/// Types that plain `AddType$` statics of face-up permanents give @p card (MANA-S7), e.g. a land type. A line with
/// `AffectedZone$ All` (or a list naming the card's zone) also applies off the battlefield; battlefield-only lines
/// give nothing there. Empty for statics the server cannot read in full (those leave type tests unknown, see
/// anyTypeChangingStatic).
QStringList grantedTypesOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// One type grant that applies to a card: its types, and what it removes first: the land subtypes
/// (`RemoveLandTypes$ True`, Blood Moon, "enchanted land is an Island") or the types of a rules::TypeRemoval.
struct TypeGrantStep
{
    QStringList types;
    bool removesLand = false;
    rules::TypeRemoval removal;
    /// CONT-GRANTS-4: `AddAllCreatureTypes$ True`: the card is every creature type while it is a creature.
    bool allCreatureTypes = false;
};

/// The grants that apply to @p card, in layer order: the order of the sources on the battlefield (the server keeps no
/// timestamps, so players in seat order, then each table in entry order). The flat list grantedTypesOf reads. A line
/// applies only in the zones its `AffectedZone$` names, so an `All` grant also changes a card in a graveyard, hand,
/// library or on the stack. RING-TEMPTS: a Ring-bearer is legendary while its Ring is level 1 or more.
QList<TypeGrantStep> typeGrantsOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// RING-TEMPTS: the Ring emblem in @p player's command zone (a token named "The Ring" with no token script), or
/// nullptr.
Server_Card *ringEmblemOf(const Server_Player *player);

/// RING-TEMPTS: the Ring level of @p player (0 with no Ring): the "level" counter of the Ring emblem, 1 to 4.
int ringLevelOf(const Server_Player *player);

/// RING-TEMPTS: the Ring emblem's built-in face: the level statics, the level triggers and their chains. The Ring is a
/// token with no Forge script of its own, so this stands in for one where the Ring's face is read (chooseFace).
const rules::CardFace &ringEmblemFace();

/// RING-TEMPTS: the continuous lines the Ring grants its current Ring-bearer at @p level (empty below level 2), as
/// `Mode$ Continuous | Affected$ Creature.IsRingbearer | AddTrigger$ ...` lines of ringEmblemFace() (stable pointers).
QList<const rules::ScriptAbility *> ringGrantLines(int level);

/// Layers @p steps over @p types in order: a removing step clears the land subtypes (also earlier grants') before
/// adding its own, an additive one just adds. @p losesAbilities is set when a removing step sets a basic land type
/// (CR 305.7): the land's own rules-text abilities go and the intrinsic ones of the new type stand.
void applyTypeGrants(QStringList &types, const QList<TypeGrantStep> &steps, bool *losesAbilities = nullptr);

/// The changeling flag after @p steps over @p types, in layer order: a grant of every creature type sets it, a later
/// removal of the creature types clears it (CR 613.7), and it holds only while the card is a creature or Kindred
/// (CR 205.3m). @p changeling is the flag from the printed keywords.
bool changelingAfter(const QStringList &types, bool changeling, const QList<TypeGrantStep> &steps);

/// True when a removing grant makes @p card a basic land type (it loses its printed abilities and triggers).
bool losesIntrinsicAbilities(const rules::CardScriptLibrary &library, const Server_Card *card);

/// A plain type grant, reading `RemoveLandTypes$ True` beside `AddType$` (Blood Moon, Conversion, "enchanted land is
/// an Island") as part of it: @p removesLandTypes says the land subtypes go before the grant's types are added.
/// `removal` holds the RemoveType, RemoveCardTypes, RemoveCreatureTypes and RemoveArtifactTypes keys; any other Remove
/// key (RemoveAllAbilities ...) leaves the grant unsupported.
rules::TypeGrant
typeGrantOf(const rules::ScriptAbility &ability, const QMap<QString, QString> &svars, bool *removesLandTypes = nullptr);
rules::TypeGrant
typeGrantOf(const rules::CardFace &face, const rules::ScriptAbility &ability, bool *removesLandTypes = nullptr);

/// E3: names the card an effect targets and/or the card that set a trigger off, for the duration of a resolve, so
/// `sharesNameWith Targeted|TriggeredCard` (and the creature/card type forms) read them in factsOf. Without a scope the
/// references stay unknown. A null card with the matching `has` flag set means "none": nothing shares with nothing.
/// Q1b adds the resolve's memory: the cards an earlier link remembered or exiled and the facts of the cards its cost
/// sacrificed or discarded, so `shares...With Remembered|Exiled|Sacrificed|Discarded` read them too.
class RefCardsScope
{
public:
    RefCardsScope(const Server_Card *targetedCard,
                  bool hasTargeted,
                  const Server_Card *triggeredCard,
                  bool hasTriggered,
                  const QList<Server_Card *> *rememberedCards = nullptr,
                  const QList<rules::CardFacts> *sacrificedFacts = nullptr,
                  const QList<rules::CardFacts> *discardedFacts = nullptr,
                  const QList<Server_Card *> *exiledCards = nullptr);
    ~RefCardsScope();
    RefCardsScope(const RefCardsScope &) = delete;
    RefCardsScope &operator=(const RefCardsScope &) = delete;
    static const RefCardsScope *current();

    const Server_Card *targeted;
    const Server_Card *triggered;
    bool targetedSet;
    bool triggeredSet;
    /// The resolve's live memory lists; a pointer stays valid while the resolve runs and its list grows.
    const QList<Server_Card *> *rememberedCards = nullptr;
    const QList<rules::CardFacts> *sacrificedFacts = nullptr;
    const QList<rules::CardFacts> *discardedFacts = nullptr;
    const QList<Server_Card *> *exiledCards = nullptr;
    /// #4651: unique for each scope opened on this thread, so what a scope keeps can't be served to a later one at the
    /// same address.
    const quint64 serial;

private:
    const RefCardsScope *previous;
};

/// Q1b: the offered trigger's objects for the selector properties `TriggeredCard`, `TriggeredAttacker`,
/// `TriggeredNewCard` and `TriggeredTarget`, for the duration of that trigger's resolve (and its target query).
/// The server opens it around an offer's resolve; buildFacts then marks every candidate card that is one of them
/// (the BoardView's facts too), and the turn history overlays them on its stored move snapshots.
/// A null object with its known flag set means the event had none of that kind (a damage trigger that hit a player
/// has no target card), which answers No; a null object that is not known leaves the property unanswerable.
/// Like RefCardsScope it is thread-local and nests (the innermost resolve wins).
class TriggeredObjectsScope
{
public:
    TriggeredObjectsScope(const Server_Card *triggeredCard,
                          const Server_Card *triggeredAttacker,
                          const Server_Card *triggeredNewCard,
                          const Server_Card *triggeredTarget,
                          bool triggeredTargetKnown,
                          const QList<Server_Card *> &triggeredCards = {},
                          bool triggeredCardsKnown = false,
                          std::optional<int> xValue = std::nullopt,
                          const QString &producedMana = QString(),
                          bool producedKnown = false,
                          bool triggeredAttackerKnown = false);
    ~TriggeredObjectsScope();
    TriggeredObjectsScope(const TriggeredObjectsScope &) = delete;
    TriggeredObjectsScope &operator=(const TriggeredObjectsScope &) = delete;
    static const TriggeredObjectsScope *current();

    const Server_Card *triggeredCard = nullptr;
    const Server_Card *triggeredAttacker = nullptr;
    /// The event recorded an attacker, even if it has since left (triggeredAttacker is then null): no live card is
    /// it, so `NotDefinedTriggeredAttacker` stays answerable (CR 400.7).
    bool triggeredAttackerKnown = false;
    const Server_Card *triggeredNewCard = nullptr;
    const Server_Card *triggeredTarget = nullptr;
    bool triggeredTargetKnown = false;
    /// `TriggeredCards`: the batch cards of a ChangesZoneAll trigger (`Defined$ TriggeredCards`), so a ValidCard$
    /// selector can tell whether it is judging one of them. The event's batch (ChangesZoneAll and kin) is every
    /// card the trigger is about together.
    QList<const Server_Card *> triggeredCards;
    bool triggeredCardsKnown = false;
    /// The trigger's count value (Forge's X: the amount of a life/damage/counter event, the batch size), read by
    /// `cmcEQX`-style tests in selectors the resolve evaluates.
    std::optional<int> xValue;
    /// `TriggeredProduced`: the mana letters the triggering tap produced, known only for a mana event.
    QString producedMana;
    bool producedKnown = false;
    /// Q1b: the shares-<Attr> reference sets, the same for every judged card of this resolve. factsOf builds them
    /// on first use (mutable: the scope is read through a const pointer).
    mutable bool refsBuilt = false;
    mutable rules::CardFacts::CardSetRef triggeredCardRefCache;
    mutable rules::CardFacts::ColorRef triggeredCardColorRefCache;
    mutable rules::CardFacts::CardSetRef triggeredAttackerRefCache;
    mutable rules::CardFacts::CardSetRef triggeredCardsRefCache;

private:
    const TriggeredObjectsScope *previous;
};

/// The last-known facts of a sacrificed @p card, read before it moves. A face-down permanent's are its public body,
/// a nameless 2/2 Creature with mana value 0 (CR 708.2a), the same mask Server_Game::noteSacrificed(QObject*) uses.
rules::CardFacts sacrificedFactsOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// Records in the turn history that @p controller sacrificed @p card; call before it moves. Finds the owner itself.
void noteSacrificeHistory(Server_Game *game, Server_Player *controller, const Server_Card *card);

/// The same with the owner known, and with @p captured (from sacrificedFactsOf) when the site read the facts earlier.
void noteSacrificeHistory(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          Server_Player *controller,
                          Server_Player *owner,
                          const Server_Card *card,
                          const rules::CardFacts *captured = nullptr);

/// The trigger event half of noteSacrifice (Mode$ Sacrificed), for a site that runs something between the two.
void noteSacrificeEvent(Server_Game *game, Server_Player *controller, Server_Card *card);

/// Notes that @p controller sacrificed @p card, both ways: the trigger event (Mode$ Sacrificed) and the turn history.
/// Call before the card moves, while it is what it was.
void noteSacrifice(Server_Game *game, Server_Player *controller, Server_Card *card);

/// What selectors need to know about @p card. @p isSource marks the card whose effect is being
/// evaluated and @p sourceAttachedTo that the source is attached to @p card. With @p source, the type and colour
/// that card chose (ChooseType / ChooseColor) are in the facts for `ChosenType` selectors. @p sourceZoneChanges is the
/// source's zone-change count as an ability token recorded it (LKI, CR 113.7a); -1 reads the source's count now.
rules::CardFacts factsOf(const rules::CardScriptLibrary &library,
                         const Server_Card *card,
                         bool youControl,
                         bool isSource = false,
                         bool sourceAttachedTo = false,
                         const Server_Card *source = nullptr,
                         bool needKeywords = true,
                         int sourceZoneChanges = -1);

/// DAMAGE-SOURCE-LKI: the keywords the source of an offered ability or trigger has for its own damage (CR 113.7a /
/// 608.2h / 702.2e / 702.15c). @p ability is the ability/trigger token, @p sourcePermanent the resolver's source
/// permanent when it has one (normally getOfferedTriggerSource()). While the source is still the same object on the
/// battlefield its keywords are read live; once it has left or come back as a new object they are its last-known
/// facts, from the token's carried facts or the event's departed card / LKI. @p sourceYouControl fills the source's
/// control relation for live keyword grants. sourceKnown false means the ability has no card source at all (a spell,
/// or an Effect's trigger); sourceKnown true with keywordsKnown false must be refused, never read as printed.
struct OwnSourceKeywords
{
    bool sourceKnown = false;
    bool keywordsKnown = false;
    bool keywordsIncomplete = false;
    const Server_Card *liveSource = nullptr; ///< non-null only when read live from the battlefield (same object)
    QStringList keywords;
    QString name; ///< source card name (the ability's name when the source card has left)
};
OwnSourceKeywords ownSourceKeywords(const rules::CardScriptLibrary &library,
                                    const Server_Card *ability,
                                    const Server_Card *sourcePermanent,
                                    bool sourceYouControl);

/// The names of the non-token permanents in the game other than @p excluded (the `NonToken` name set of a
/// `sharesNameWith NonToken` check, minus the card being judged). Names come from the same readers as factsOf, so a
/// copy (CR 707.2) leaves the set unknown and a split card's halves count only off the stack (CR 712.8e / 709.5d).
/// Mana values are not filled.
rules::CardFacts::NameRef
nonTokenNamesExcluding(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *excluded);

/// NAME-IN-EFFECT: the name @p card has in the game right now because an effect changed it, or empty when none does:
/// the latest Animate `Name$` buff on it (by timestamp), else a copy exception's `NewName$`. Name checks (factsOf) and
/// the legend rule read this; script lookups keep Server_Card::getName().
QString nameInEffect(const rules::CardScriptLibrary &library, const Server_Card *card);

/// DAMAGED-BY: fills `DamagedBy <selector>` on @p facts from this turn's damage history. Each card that damaged
/// @p card (keyed by @p zoneChanges, or the card's own when negative) becomes a nested source fact, with @p source
/// marked `Self`, the card @p source is attached to marked for `Equipped` / `Enchanted`, and the cards in
/// @p remembered marked remembered. The history is not read (the property then answers Unknown) when automation
/// is off or it was truncated.
void fillDamagedByFacts(rules::CardFacts &facts,
                        const rules::CardScriptLibrary &library,
                        Server_Game *game,
                        const Server_Card *card,
                        int zoneChanges,
                        const Server_Card *source,
                        int sourceZoneChanges = -1,
                        const QList<const Server_Card *> *remembered = nullptr);

/// SHARES-VALID-REF: fills `CardFacts::selectorRefs` for every nested `Valid <selector>` reference @p selector names
/// (`sharesCreatureTypeWith Valid Creature.YouCtrl`), from the battlefield cards matching the nested selector, read
/// as controlled by @p youId. Each reference costs one board pass; a reference not in @p selector is left unset, so
/// it answers Unknown rather than "every card". Nothing is filled when @p youId is unknown (< 0).
void fillSelectorRefFacts(rules::CardFacts &facts,
                          const rules::ValidSelector &selector,
                          Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int youId,
                          const Server_Card *source = nullptr);

/// EXILED-WITH: the id and zone-change count of the last object @p host was that exiled a card, from the records in
/// @p entries. Records are not in that order: an ability of an older object can resolve after one of a newer object
/// (CR 400.7). Leaves both alone when there is no record.
void lastExilingObject(const QList<EffectStatic> &entries, const Server_Card *host, int &hostId, int &hostChanges);

/// GRAVE-HOST: the card in the graveyard @p aura enchants when it is still the same object that was recorded (its
/// zone-change count matches the recorded one), or null when it left that graveyard (CR 400.7).
Server_Card *graveyardHostCard(const Server_Game *game, const Server_Card *aura);

/// Re-reads the `YouCtrl` / `AttachedTo You` answers of @p facts' nested attachment facts (the host and the cards
/// attached to it, and the source's facts) for the player @p youId, after factsOf built them for the card's own
/// controller.
void rebaseNestedYou(rules::CardFacts &facts, int youId);

/// The cards imprinted on @p source as count facts (`Imprinted$Amount`, `Imprinted$CardManaCost`, ...), owned
/// relative to @p viewer. Empty when nothing is imprinted; a face-down card keeps its hidden values unknown.
QList<rules::CardFacts>
imprintedFacts(const rules::CardScriptLibrary &library, const Server_Card *source, const Server_Player *viewer);

/// COMBAT-SELECTOR-PROPS: fills `blockingSource`, `blockedBySource` (from @p source) and `blockingTriggeredAttacker`
/// (from @p triggerAttacker, the attacker of an offered attack or block trigger) on the facts of battlefield card
/// @p card. Each stays unknown unless its reference is a permanent on a battlefield, has a combat entry (the attacker)
/// and the blocks are settled. @p remembered (the cards an Effect remembered) fills `blockingRemembered`,
/// `blockedRemembered` and `blockedByRemembered`; `blockedThisTurn` reads the current combat. @p snapshot (copied by
/// snapshotCombatRelations before a cost sacrificed the source) answers the two source-relative forms while the
/// source is gone. Only boards built for ValidSelector::parse(..., {.allowX = allowCombatRefs}) call it.
void fillCombatRelations(rules::CardFacts &facts,
                         const Server_Card *card,
                         const Server_Card *source,
                         const Server_Card *triggerAttacker,
                         const CombatState &combat,
                         const Server_Player *you = nullptr,
                         const QList<Server_Card *> *remembered = nullptr,
                         const CombatBlockSnapshot *snapshot = nullptr);

/// COMBAT-SAC-SOURCE: copies @p source's block relations onto @p token, the ability being put on the stack, before
/// its cost is paid. The target check and the resolve read them back through fillCombatRelations when the cost has
/// sacrificed the source. Blocks still being chosen are not copied (nothing is settled yet).
void snapshotCombatRelations(Server_Card *token, const Server_Card *source, Server_Game *game);

/// What a `Mode$ SpellCast` trigger sees of @p card just cast: factsOf plus its colours (the script's `Colors:` line,
/// else those of its mana cost; a `Colors:colorless` card has none). Colours are unknown for a card with no script.
rules::SpellFacts spellFactsOf(const rules::CardScriptLibrary &library, const Server_Card *card, bool youControl);

/// CR 202.3e: counts the X an X spell on the stack was cast with into @p facts' mana value (the printed cost counts X
/// as 0). The mana value becomes unknown when the server never charged an X for it. A card not on the stack, or one
/// with no X in its cost, is left alone.
void addPaidXToManaValue(const rules::CardScriptLibrary &library, const Server_Card *card, rules::CardFacts &facts);

/// The card's printed P/T as integers: the script's for a card with one, otherwise the P/T the client
/// supplied when the card entered. False for a script P/T like `*` or a card with no integer base.
/// ETB-CLONE-MODS: lets a copy's set power / toughness replace the copied values in @p power / @p toughness.
void applyCopyPt(const Server_Card *card, int &power, int &toughness);
bool basePtOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &power, int &toughness);

/// Fills every player's public numbers and whether @p controller is the monarch into @p board.
void fillPlayerNumbers(rules::BoardView &board, const QList<Server_Player *> &players, const Server_Player *controller);

/// The times @p player has cast their commanders from the command zone (each cast adds one step of commander tax);
/// unset when a tax counter was deleted by hand.
std::optional<int> commanderCastCount(const Server_Player *player);

/// What counts and conditions can see from @p source's side of the table: the battlefield, graveyards and
/// hand sizes. Face-down permanents carry no types.
rules::BoardView buildBoard(const QList<Server_Player *> &players,
                            const rules::CardScriptLibrary &library,
                            const Server_Player *controller,
                            const Server_Card *source,
                            bool typesMutable);

/// Same as buildBoard(), returning a shared pointer reused from the active BoardEvalCache when available.
/// When @p includeKeywords is false, battlefield facts carry printed keywords only (useful for gates that never
/// inspect keywords).
std::shared_ptr<const rules::BoardView> buildBoardShared(const QList<Server_Player *> &players,
                                                         const rules::CardScriptLibrary &library,
                                                         const Server_Player *controller,
                                                         const Server_Card *source,
                                                         bool typesMutable,
                                                         bool includeKeywords = true);

/// buildBoardShared() for a board read on behalf of @p game: the shared board when @p controller sits in @p game
/// (buildBoard already reads yourTurn from the controller's own game), else a copy whose yourTurn is read from
/// @p game's active player.
std::shared_ptr<const rules::BoardView> buildBoardSharedForGame(Server_Game *game,
                                                                const QList<Server_Player *> &players,
                                                                const rules::CardScriptLibrary &library,
                                                                Server_Player *controller,
                                                                const Server_Card *source,
                                                                bool typesMutable);

/// The game's turn history as selectors see it: the game's own history, or while a trigger resolves a shallow copy
/// carrying that trigger's objects (`TriggeredCard` and kin) for the stored move snapshots. Null when the game keeps
/// no history.
std::shared_ptr<const rules::TurnHistory> turnHistoryFor(Server_Game *game);

/// Whether measuring @p condition can depend on the specific source permanent (vs only its controller and the board).
bool conditionNeedsSource(const rules::StaticCondition &condition, const QMap<QString, QString> &svars);

/// Whether measuring @p condition can read keyword facts on battlefield permanents.
bool conditionReadsKeywords(const rules::StaticCondition &condition, const QMap<QString, QString> &svars);

/// A trigger's intervening-if gate (spec.gate: `CheckSVar$`, `IsPresent$`, `Condition$`) measured from @p controller's
/// side of the table now. Yes when the trigger has no gate. Unknown when something it reads can't be known; the caller
/// then still offers or resolves.
/// @p triggeredCard is the card the event was about (the creature that entered), when the caller has it: the
/// `Condition$ Evolve` gate compares it with the source.
/// @p context is the trigger's event facts, when the caller has them: `TriggeredDefender.withMostLife` reads the
/// attacked player from it.
rules::Match phaseGateHolds(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const rules::TriggerSpec &spec,
                            const rules::CardFace &face,
                            const Server_Player *controller,
                            const Server_Card *source,
                            const Server_Card *triggeredCard = nullptr,
                            const rules::TriggerContext *context = nullptr,
                            const DepartedEventCard *departed = nullptr,
                            const QList<int> *rememberedPlayers = nullptr);

/// Just @p condition (one gate expression), measured from @p controller's side now: what `ResolvingCheck$ <key>`
/// judges again as the trigger resolves, without the trigger's other gate expressions or its zone/designation
/// checks. Yes when the condition is not conditional.
rules::Match gateConditionHolds(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const rules::StaticCondition &condition,
                                const rules::CardFace &face,
                                const Server_Player *controller,
                                const Server_Card *source,
                                const Server_Card *triggeredCard = nullptr,
                                const rules::TriggerContext *context = nullptr,
                                const DepartedEventCard *departed = nullptr);

/// True while a Layer 4/5 type or colour walk is judging a selector (printed types/keywords only).
bool isGrantingTypes();

/// Facts read halfway through a keyword removal or a pair check: the card still has a keyword or a partner that it may
/// be about to lose, and a selector can ask for either, so they (and what is judged from them) aren't kept. Also while
/// a name static's Affected$ is matched (#4651): the name it sets is left out of those facts.
bool readingHalfway();

/// #4651: watches one read whose answer a BoardEvalCache keeps. keep() is false when the read was halfway
/// (readingHalfway()), or when it ran while greatestPower's board was being filled and a selector met a board
/// comparison those facts leave out (rules::boardReadMissCount()): that answer is no answer for a plain read. Most
/// reads under the board fill meet none, and stay cached.
class KeepableRead
{
public:
    KeepableRead();
    [[nodiscard]] bool keep() const;

private:
    quint64 missesBefore;
};

/// The walk states above, and the others that change what factsOf answers, as one number: two reads of a board with the
/// same number see the same facts. -1 while a resolving ability lends the facts its objects (those are never shared).
int factsWalkFlags();
/// #4651: factsWalkFlags() as it would be without the resolving ability's objects; never -1.
int factsWalkFlagsBesideResolveObjects();

/// How many times this thread worked out a card's facts from scratch (not served from a BoardEvalScope). For tests.
quint64 factsBuiltCount();
/// #4651: how many times this thread read a whole board in buildBoardShared (not served from a BoardEvalScope). For
/// tests.
quint64 boardsBuiltCount();

/// The one evaluator of a static's condition (`IsPresent$`, `CheckSVar$`, `Condition$`...) as it stands now for
/// @p controller: Yes when it holds or there is none, No when it certainly does not, Unknown when the server can't
/// measure it (an unsupported form, or an SVar it can't read). Each caller decides what Unknown means for it.
rules::Match staticConditionMatch(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const rules::StaticCondition &condition,
                                  const rules::CardFace &face,
                                  Server_Player *controller,
                                  const Server_Card *source);

/// Whether some static or effect in force has the parameter @p key, or may grant a static that has it
/// (rules::staticMayCarry). Reads the script text only, so it is cheap outside a BoardEvalScope too.
bool boardStaticMayCarry(Server_Game *game, const rules::CardScriptLibrary &library, const QString &key);

/// True when any face-up permanent has a static that adds, removes or sets types. Then no type test
/// on a battlefield card can be trusted.
bool anyTypeChangingStatic(const QList<Server_Player *> &players, const rules::CardScriptLibrary &library);

/// Whether @p ability, a line of @p source, only decides by a devotion of @p controller that the server can count
/// whether @p source is a creature (a Theros God), and no other effect could change its types. factsOf then has them
/// right. With another such effect the order they apply in (CR 613.8) isn't worked out here, so the answer is no.
bool typeSettledByDevotion(const rules::ScriptAbility &ability,
                           const QMap<QString, QString> &svars,
                           const Server_Card *source,
                           const Server_Player *controller,
                           const QList<Server_Player *> &players,
                           const rules::CardScriptLibrary &library);

/// CR 702.131: number of permanents @p player controls (live battlefield cards excluding phased-out and ability
/// tokens).
int countControlledPermanents(const Server_Player *player);

/// Corrupted: @p player has three or more poison counters, read on the live board.
bool controllerIsCorrupted(const Server_Player *player);

/// Whether @p player controls more lands than @p you (the source's controller), counted on the live battlefield with
/// the types the permanents have now (granted ones included). Unset when a count can't be read: no library, or a
/// permanent whose types are hidden (face-down) or mutable (a type-changing static). Callers answer Unknown then, and
/// a restriction must not apply on Unknown.
std::optional<bool> controlsMoreLandsThanYou(const rules::CardScriptLibrary &library,
                                             const Server_Player *player,
                                             const Server_Player *you);

/// Whether @p player controls strictly more permanents than each other live player: the
/// `Player.withMostPermanentInPlay` word (Forge's "more permanents than each other player"; a tie names nobody).
/// Unset without a board to read.
std::optional<bool> controlsMostPermanents(const Server_Player *player);

/// Whether @p player has more (or, with @p fewer, fewer) of @p count than @p reference: the comparison a
/// `Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanTriggeredPlayer` target form carries. Unset when a count
/// can't be read (a hidden or type-mutable permanent, a graveyard card whose types are hidden): the caller answers
/// Unknown and a restriction must not apply on Unknown.
std::optional<bool> playerCompareHolds(const rules::CardScriptLibrary &library,
                                       rules::PlayerSpec::CompareCount count,
                                       bool fewer,
                                       const Server_Player *player,
                                       const Server_Player *reference);

/// CR 702.131b: grants the city's blessing to any live player controlling 10+ permanents and a face-up Ascend
/// permanent.
void checkPermanentAscend(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges);

/// What @p target is now, as a target of the stack object @p spell. @p leftZone is the zone it left when it is already
/// out of it.
VanishedTarget targetFacts(Server_Game *game,
                           const Server_Card *spell,
                           Server_ArrowTarget *target,
                           const Server_CardZone *leftZone = nullptr);

/// CR 608.2b: the target @p arrow points to has left, and the arrow goes with it: counts it in the vanished targets of
/// the stack object the arrow starts at and remembers what it was and which links it was chosen for. Call before the
/// move, so the card is still in its zone, or name the zone it left in @p leftZone. A multi-link spell keeps the target
/// on its own link, which then does nothing, so the other links keep theirs.
void noteTargetVanished(Server_Game *game, const Server_Arrow *arrow, const Server_CardZone *leftZone = nullptr);

} // namespace serverrules

#endif
