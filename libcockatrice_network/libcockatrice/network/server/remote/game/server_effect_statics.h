#ifndef SERVER_EFFECT_STATICS_H
#define SERVER_EFFECT_STATICS_H

#include "copy_origin_ptr.h"
#include "effect_duration.h"
#include "remembered_object.h"

#include <QList>
#include <QMap>
#include <QMetaType>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>
#include <optional>

class Server_Card;
class Server_Game;
class Server_Player;
struct TriggerEventRecord;

namespace rules
{
class CardScriptLibrary;
}

/**
 * One resolved `Effect` whose static ability lasts until end of turn (FX-S1). Kept by Server_Game as ids and the
 * SVar name only: the static's text is read from the source card's script each time a compute needs it, so nothing
 * is copied. The list is cleared by the turn-ended hook, pruned when its source or controller leaves, and read
 * by the P/T, keyword and combat-restriction computes like a permanent's `S:` lines.
 */
struct EffectStatic
{
    int controllerId = -1;    ///< who the static's "You" is: the player who resolved the Effect
    int sourcePlayerId = -1;  ///< whose card made it (the spell's owner, or the trigger source's controller)
    int sourceCardId = -1;    ///< that card, wherever it is now (the graveyard once a spell has resolved)
    QStringList statics;      ///< the SVars of the source's script that hold the static lines; empty for triggers only
    QStringList replacements; ///< FX-REPL: the SVars of the source's script that hold the effect's replacement lines
    int id = -1;          ///< FX-S3: assigned by Server_Game::addEffectStatic; offered triggers name their effect by it
    QStringList triggers; ///< FX-S3: the SVars of the source's script that hold the effect's trigger lines
    /// EFFECT-ABILITIES: the SVars `Abilities$` names, activated abilities the effect object itself has. They are
    /// offered on @ref emblemCardId, the display card in its controller's command zone, like a permanent's.
    QStringList abilities;
    int emblemCardId = -1; ///< the command-zone card carrying @ref abilities, -1 when there is none
    QString emblemName;    ///< that card's name and text, kept so an undo can make it again after it ended
    QString emblemText;
    /// How long it lasts (D2 DURATION-EFFECTS). EndOfTurn (the default) lapses with the turn; untilTurnOf(controller)
    /// (`UntilYourNextTurn`) when its controller's next turn begins; permanent() (an emblem, FX-S3) is kept past the
    /// end of the turn; endOfCombat() (`UntilEndOfCombat`) see serverrules::expireEndOfCombatEffects. A delayed trigger
    /// made for this turn only is EndOfTurn, any other one permanent().
    serverrules::Duration duration;
    /// An emblem: kept for the rest of the game.
    bool isPermanent() const
    {
        return duration.kind == serverrules::Duration::Kind::Permanent;
    }
    QList<RememberedObject> remembered; ///< FX-S4: `RememberObjects$`, what `IsRemembered` in the static means
    /// CR 608.2h: what the one remembered permanent could be copied as when it left the battlefield, for an effect with
    /// @ref replacements (Mystic Reflection). Null while it is there, or when the server can't copy it.
    CopyOriginPtr leftCopyOrigin;
    /// The names the remembered cards had when the effect was made: `sharesNameWith Remembered` in a "can't be cast"
    /// line keeps them after the card has moved on (Reflector Mage). Empty when a card that leaves is forgotten.
    QStringList rememberedNames;
    bool exileOnMoved = false;          ///< FX-S4: the effect ends when a remembered card leaves its zone
    bool forgetOnMoved = false;         ///< FX-S4: a remembered card that leaves its zone is dropped from the set
    bool forgetOnPhasedIn =
        false;                  ///< a remembered card that is phased in is dropped; the effect ends when none is left
    bool phaseInTapped = false; ///< forgetOnPhasedIn: the cards it holds phase in tapped when its source is gone
    /// `ExileOnMoved$ Zone` with nothing remembered: the effect ends when its source card leaves that zone
    /// (@ref exileOnMovedSourceZones), the object its lines read as `EffectSource`.
    bool exileOnMovedSource = false;
    QStringList exileOnMovedSourceZones; ///< the zone names (ZoneNames) the source is watched in
    /// The source's zone-change count when the effect was made: a card that left and came back is a new object.
    int watchedSourceZoneChanges = -1;
    /// `Boon$ True`: the effect's trigger; once its last use resolves the effect is removed (undo puts it back).
    bool boon = false;
    /// `BoonAmount$ N`: the boon's remaining offers (0 when not a boon). Each offer spends one; the effect is
    /// removed when the last one resolves (server_card_effects BOON).
    int boonRemaining = 0;
    /// CE6: the effect ends when an imprinted card leaves the zone it was imprinted in (an end trigger on
    /// `IsImprinted`; `exileOnMoved` is the same for the remembered set).
    bool exileOnImprintedMoved = false;
    /// CS6: `ForgetOnCast$ <selector>`: the effect waits for the next spell its controller casts that the selector
    /// matches, then is bound to it (@ref boundSpell): its statics apply to that spell only, and it ends when the spell
    /// leaves the stack. Unbound, its statics apply to nothing.
    QString forgetOnCast;
    bool castBound = false;
    RememberedObject boundSpell; ///< the spell (object, zone, zone-change count at the cast) once @ref castBound
    bool forgetUntapped = false; ///< `Duration$ UntilTargetedUntaps`: a remembered card is dropped once untapped
    QString forgetCounter;       ///< `ForgetCounter$`: a remembered card with none of this counter type left is dropped
    bool remembers = false;      ///< the effect has a remembered set (it may have emptied)
    /// F3-9: `ImprintCards$`: the effect keeps an imprinted set (@ref imprinted), read as `IsImprinted`.
    bool imprints = false;
    /// CE5: `ImprintCards$`, kept apart from @ref remembered so one effect can hold both
    /// (`Card.IsImprinted+IsRemembered` reads the cards in both). ForgetOnMoved$/ExileOnMoved$ watch @ref remembered
    /// only.
    QList<RememberedObject> imprinted;
    /// `DelayedTrigger | RememberNumber$ True`: the number the setting-up resolve remembered (a countered spell's mana
    /// value), read by the trigger's chain as `Count$RememberedNumber`.
    std::optional<int> rememberedNumber;
    /// `SetChosenNumber$`: the number the resolve stamped on the effect, read by its cost statics as
    /// `Count$ChosenNumber`.
    std::optional<int> chosenNumber;
    /// The name or colour the spell that made this effect chose (`ChooseColor` / `NameCard` of the same resolve):
    /// the choice outlives the spell, so an Effect-hosted line reads it as `ChosenColor` / `NamedCard`.
    QString chosenName;
    QString chosenColor;
    /// The player an earlier `ChoosePlayer` link of the resolve picked, read by a combat static as `ChosenPlayer`.
    std::optional<int> chosenPlayerId;
    /// FX-S4-PLAYER: `RememberObjects$ TriggeredPlayer`: the effect remembers a player (the triggering event's
    /// player), read by its static as `ControlledBy Remembered`, instead of a card.
    bool remembersPlayer = false;
    QList<int> rememberedPlayers; ///< FX-S4-PLAYER: the player ids @ref remembersPlayer remembered
    // DELAY-S1: a delayed trigger. Its one trigger is offered once, at the named moment, and the entry then waits for
    // that offer to leave the stack. It outlives its source card moving (found by object, never dereferenced unless
    // found).
    bool delayed = false;
    /// EXTRA-TURN-DELAYED: true when @ref triggers holds an `AddTurn` link's `ExtraTurnDelayedTrigger$` SVar (parsed
    /// with extraTurnDelayedTriggerLine). @ref delayedExecute overrides `Execute$` when non-empty (abilities sharing
    /// the same delayed trigger SVar with different executes, e.g. normal vs Cleave).
    bool extraTurnDelayed = false;
    QString delayedExecute;
    /// EXTRA-TURN-DELAYED: source identity captured at plan time so a copied spell or token copy retired on zone
    /// change still runs its delayed trigger and any chained DB$ Effect it creates.
    bool detachedSource = false;
    QString sourceName;
    QString sourceProviderId;
    QString sourceActiveFace;
    QString sourceCopyOf;
    QString sourceTokenScript;
    /// MDFC / transforming source: the script and face the effect's lines were read from when it resolved. The card's
    /// `activeFace` is cleared once it leaves the battlefield (a planeswalker's own `-7` can take it to the graveyard
    /// first), so a permanent effect (an emblem) keeps reading the face it was made by (CR 114.3). Empty: use the
    /// source card's printed face.
    QString faceScript;
    QString faceName;
    /// SPAWNER-REF: the event record of the trigger that made this delayed trigger, read by `Spawner>` subjects of
    /// its chain when the offer resolves. Null for an effect no trigger spawned.
    std::shared_ptr<const TriggerEventRecord> spawnerEvent;
    /// #3083, #3403: the last known information of a copy of a spell, or of a token whose ability made this effect (both
    /// stop existing when they leave their zone). In no zone's card list; effectSourceCard returns it once the source is
    /// gone. Null for every other source and for an effect tied to its host. Not part of an entry's identity.
    std::shared_ptr<Server_Card> spellCopy;
    bool armed =
        true; ///< false until the end of the turn it was made in (NextTurn$): a lapsing entry is kept till then
    bool fired = false; ///< its offer was made; it offers nothing more
    /// `OneOff$ True` on these triggers: each is spent after its one offer, the entry keeping its other triggers.
    QStringList oneOffTriggers;
    /// The one-off triggers already offered: skipped at their original ordinal, so a pending offer keeps its place.
    QSet<QString> spentTriggers;
    /// S5-1: every entry has it: recordObjects fills it in from the ids when the maker didn't.
    const Server_Card *sourceCard = nullptr;
    QPointer<QObject> sourceObject = {}; ///< the same card, null once it is deleted (see RememberedObject::object)
    bool sourceRecorded = false;         ///< whether sourceObject was set
    /// Never-reused serial of @ref sourceCard (0: unknown). Matches retired/deleted token sources without
    /// dereferencing sourceCard or colliding on reused card ids (CR 400.7).
    quintptr sourceSerial = 0;
    /// `UntilHostLeavesPlayOrEOT`: sourceCard's zone-change count when the effect was made (-1: not tied to its host).
    /// The effect then ends as soon as that object is no longer on a battlefield, and at end of turn anyway.
    int hostZoneChanges = -1;
    /// CHANGEZONE-DURATION: `Duration$ UntilHostLeavesPlay`. sourceCard is the host (an object, never dereferenced
    /// unless found on a battlefield), remembered[0] the exiled card. Returned by exilelinks::returnOrphaned once the
    /// host has left every battlefield, and dropped when the exiled card leaves exile by any other means.
    bool exileLink = false;
    /// t8-777: `ReturnAbility$` on an exile link: the trigger returnPlayerId (who exiled the card) gets when it returns
    /// matching returnValid. The host's name, printing and face are those the trigger is made from.
    QString returnSvar;
    QString returnValid;
    QString returnText;
    QString returnName;
    QString returnProviderId;
    QString returnFace;
    int returnPlayerId = -1;
    /// EXILED-WITH: a record that sourceCard's ability exiled remembered[0] (`Defined$ ExiledWith`). sourceCardId is
    /// the host's id then, which tells a host that left and came back (a new object) from the one that exiled the card.
    /// Kept while the card stays in exile.
    bool exiledWith = false;
    /// EXILED-WITH: this record was written by CostPayer for a card exiled to pay the host's own cost (so the host's
    /// cost exiles are known, not paid by hand).
    bool fromCost = false;
    /// EXILED-WITH (CR 607.2a): the card whose ability exiled remembered[0], by its script's front face
    /// (serverrules::linkedCardOfAbility). Not the host's name: the host may be, or have been, a copy of that card.
    /// Empty: not known. Read only through serverrules::readsExiledWithRecord.
    QString exiledByCard;
    /// KW-HAUNT: sourceCard is the creature remembered[0] haunts (the exiled card stays in exile). Kept while the
    /// haunting card sits in exile and the haunted creature is the same object on a battlefield; the `HauntedBy`
    /// selector reads it.
    bool hauntLink = false;
    /// MELD (#2067): with exiledWith, sourceCard is a melded permanent and remembered[0] the other half it is
    /// represented by. exilelinks::followMelded moves that half to wherever the melded permanent goes.
    bool melded = false;
    /// EXILED-WITH: sourceCard's zone-change count when the record was made (-1: unstamped, compare sourceCardId).
    /// A host that left and came back is a new object: its count differs. A change of controller leaves it
    /// alone, though it gives the card a new id.
    int sourceZoneChanges = -1;
    /// DELAYED-LKI (CR 608.2h, CR 400.7): a delayed trigger's X reads its source while that object is still on the
    /// battlefield; once it has left, the last values seen there stand in. lkiZoneChanges is the zone-change count of
    /// the object the snapshot describes (-1: none taken); the rest is what it had on the battlefield then.
    int lkiZoneChanges = -1;
    std::optional<int> lkiPower;
    std::optional<int> lkiToughness;
    std::optional<QMap<QString, int>> lkiCounters;
    /// TIMESTAMPS (CR 613.7): game timestamp when this effect was created (excluded from operator== so undo and
    /// Stackable$ False deduplication continue to match by value).
    quint64 timestamp = 0;

    bool operator==(const EffectStatic &o) const
    {
        return controllerId == o.controllerId && sourcePlayerId == o.sourcePlayerId && sourceCardId == o.sourceCardId &&
               statics == o.statics && replacements == o.replacements && id == o.id && triggers == o.triggers &&
               abilities == o.abilities && isPermanent() == o.isPermanent() &&
               (duration.kind == serverrules::Duration::Kind::UntilPlayerTurn) ==
                   (o.duration.kind == serverrules::Duration::Kind::UntilPlayerTurn) &&
               extraTurnDelayed == o.extraTurnDelayed && delayedExecute == o.delayedExecute &&
               detachedSource == o.detachedSource && sourceName == o.sourceName &&
               sourceProviderId == o.sourceProviderId && sourceActiveFace == o.sourceActiveFace &&
               sourceCopyOf == o.sourceCopyOf && sourceTokenScript == o.sourceTokenScript &&
               faceScript == o.faceScript && faceName == o.faceName;
    }
};
Q_DECLARE_METATYPE(EffectStatic) // STATIC-ENDS: an ended effect rides in its undo step

struct ResolveUndoStep;

namespace serverrules
{

/// Sweeps the `UntilEndOfCombat` effects (Server_Game::sweepDurations) when a change from @p fromPhase to @p toPhase
/// ends a combat phase: the game leaves begin of combat..end of combat, or goes back from end of combat into another
/// combat. Call before anything of @p toPhase happens, so an effect made as the next combat begins is kept.
void expireEndOfCombatEffects(Server_Game *game, int fromPhase, int toPhase);

/// The card whose script holds @p entry's lines, or null once the effect has lost it: a delayed trigger follows its
/// source object anywhere, a host-bound effect only while that object stays on a battlefield (under anyone's control),
/// and any other effect follows the card too, or looks it up by id when the object isn't there. A retired spell
/// copy's effect reads its @ref EffectStatic::spellCopy snapshot.
Server_Card *effectSourceCard(Server_Game *game, const EffectStatic &entry);

/// #3083: a snapshot of the spell copy @p copy for @ref EffectStatic::spellCopy. It names its owner's graveyard as its
/// zone, where the card of any other resolved spell is, without being listed there.
std::shared_ptr<Server_Card> snapshotSpellCopy(const Server_Card *copy);

/// The card's printed face from @p entry's captured metadata when @ref EffectStatic::detachedSource is set and the
/// source card itself has been retired (CR 707.10 / 603.7).
const rules::CardFace *detachedFaceOf(const rules::CardScriptLibrary &library, const EffectStatic &entry);

/// The face @p entry's lines are read from while its source @p card still exists: the face recorded when the effect
/// resolved (@ref EffectStatic::faceName), else @p card's printed face.
const rules::CardFace *entryFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card,
                                   const EffectStatic &entry);

/// An active effect static with its card and script resolved.
struct EffectStaticSource
{
    Server_Player *controller = nullptr;
    const Server_Card *card = nullptr;     ///< the card whose script holds the static (null for a retired token)
    const rules::CardFace *face = nullptr; ///< its face
    rules::ScriptAbility ability;          ///< the static line, parsed (an effect naming several has one source each)
    QString description;                   ///< "Card name: what it does", for the game state
    QString sourceName;                    ///< captured name, valid even when @ref card is null
    bool remembers = false;                ///< FX-S4: the static reads `IsRemembered` from @ref remembered
    QList<const Server_Card *> remembered = {}; ///< the remembered cards still in their zones
    bool remembersPlayer =
        false; ///< FX-S4-PLAYER: the static reads `ControlledBy Remembered` from @ref rememberedPlayers
    QList<int> rememberedPlayers = {}; ///< the remembered players still in the game
    quint64 timestamp = 0;             ///< TIMESTAMPS (CR 613.7): from EffectStatic::timestamp
    std::optional<int> chosenNumber;   ///< `SetChosenNumber$`: read by a cost static as `Count$ChosenNumber`
    QString chosenColor;               ///< the spell's chosen colour, read by a line as `ChosenColor`
    QString chosenName;                ///< the spell's chosen name, read by a line as `NamedCard`
    std::optional<int> chosenPlayerId; ///< the player a `ChoosePlayer` link picked, read as `ChosenPlayer`
    /// CS6: a `ForgetOnCast$` effect bound to a spell: its statics apply to that card only (null for any other effect).
    const Server_Card *scopedTo = nullptr;
    bool imprints = false;                     ///< F3-9/CE5: the static reads `IsImprinted` from @ref imprinted
    QList<const Server_Card *> imprinted = {}; ///< CE5: the imprinted cards still in their zones
    /// Remembered cards now on the stack as a spell cast from their remembered zone (see rememberedObjectCast).
    QList<const Server_Card *> rememberedCast = {};
    /// Remembered battlefield cards that left it since (one zone change on): their dies / leaves-the-battlefield triggers
    /// still look back at the static (CR 603.6c / 603.10a). Identity only; never read as a live permanent.
    QList<const Server_Card *> rememberedLeft = {};
    QStringList rememberedNames = {}; ///< from EffectStatic::rememberedNames
};

/// CS6: the sources of the `ForgetOnCast$` effects that are bound to a spell on the stack (effectStaticSources leaves
/// every `ForgetOnCast$` effect out). Each has @ref EffectStaticSource::scopedTo set; a reader applies it to that card
/// only. An effect still waiting for its spell has no source.
QList<EffectStaticSource> scopedEffectStaticSources(Server_Game *game, const rules::CardScriptLibrary &library);

/// CS6: binds each unbound `ForgetOnCast$` effect that @p caster controls and whose selector matches @p spell (just put
/// on the stack by @p caster) to it.
void bindForgetOnCast(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Player *caster,
                      Server_Card *spell);

/// CS6: unbinds the effects bound to @p spell (a borrowed cast taken back): they wait for the next spell again.
void unbindForgetOnCast(Server_Game *game, const Server_Card *spell);

/// CS6: ends every bound `ForgetOnCast$` effect whose spell has left the stack. When this command recorded a resolve,
/// the ending is a step of that resolve's undo unit (undoResolve brings the effect back, bound to the spell once it is
/// on the stack again).
void endSpentForgetOnCast(Server_Game *game);

/// CS6: runs endSpentForgetOnCast when the command that made it returns (after the resolve record is pushed).
struct ForgetOnCastSweep
{
    explicit ForgetOnCastSweep(Server_Game *_game) : game(_game)
    {
    }
    ForgetOnCastSweep(const ForgetOnCastSweep &) = delete;
    ForgetOnCastSweep &operator=(const ForgetOnCastSweep &) = delete;
    ~ForgetOnCastSweep()
    {
        endSpentForgetOnCast(game);
    }
    Server_Game *game;
};

/// Records the live cards @p entry names by identity (sourceObject, RememberedObject::object) and the zone-change count
/// of a remembered card that has none yet. Does nothing for what is recorded already. Called by
/// Server_Game::pruneEffectStatics, so at the end of the command that made the entry.
void recordObjects(Server_Game *game, EffectStatic &entry);

/// DELAYED-LKI: refreshes the last-known snapshot of a delayed trigger's source while that object is on a
/// battlefield. Does nothing once it has left (the snapshot then stays as the last values seen there).
void refreshSourceLki(Server_Game *game, const rules::CardScriptLibrary &library, EffectStatic &entry);

/// DELAYED-LKI: the card @p entry's delayed trigger reads its X from if it is still the same object on a battlefield
/// (CR 400.7), else nullptr: the caller reads the entry's snapshot instead.
const Server_Card *liveDelayedSource(Server_Game *game, const EffectStatic &entry);

/// The card @p object names wherever it is now, or nullptr: deleted, or held by no live player. It may have changed
/// zones since; rememberedObjectPresent tells.
Server_Card *rememberedCard(Server_Game *game, const RememberedObject &object);
/// sameObject() following a token that undo made again (same stable serial).
Server_Card *sameObject(Server_Game *game, const RememberedObject &object);

/// Whether the card @p object names is still in its watched zone of a live player, under anyone's control and without
/// having left it meanwhile (CR 400.7).
bool rememberedObjectPresent(Server_Game *game, const RememberedObject &object);

/// Whether the card @p object names was cast from its watched zone and is now on the stack, one zone change on (CR
/// 400.7: the spell is a new object, but the cast is the very act the effect's permission was for). The effect keeps
/// it while it pays (Abstruse Appropriation's mana conversion); it is let go once the spell leaves the stack.
bool rememberedObjectCast(Server_Game *game, const RememberedObject &object);

/// Marks @p facts for the effect @p source being judged: the card is remembered by it or not. Leaves the property
/// unanswerable when the effect remembers nothing.
void markRemembered(rules::CardFacts &facts, const EffectStaticSource &source, const Server_Card *card);
/// DELAYED-TRIGGER: marks @p facts for the effect trigger @p effectId judging a card that just left @p originZone
/// (empty for an event that moves nothing) for @p destinationZone (empty when the event names no destination):
/// remembered when it is one of the cards the trigger carries and it is at either end of that move, as the same
/// object (a card that left and came back is new). The destination is read because a delayed trigger set up after its
/// card already moved remembers it where it arrived, and then watches that card enter again. Leaves @p facts alone for
/// an entry that remembers nothing. @p eventZoneChanges is the count the card had when the event was raised (-1: not a
/// zone-change event): it is matched instead of the card's current count, which has moved on if the card came back.
void markTriggerRemembered(rules::CardFacts &facts,
                           Server_Game *game,
                           int effectId,
                           const Server_Card *subject,
                           const QString &originZone,
                           const QString &destinationZone = {},
                           int eventZoneChanges = -1);

/// An active effect with triggers (FX-S3), its card and script resolved.
struct EffectTriggerSource
{
    int effectId = -1;
    Server_Player *controller = nullptr;
    Server_Card *card = nullptr;           ///< the card whose script holds the trigger lines
    const rules::CardFace *face = nullptr; ///< its face
    QStringList triggers;                  ///< the trigger SVars, in `Triggers$` order
    QSet<QString> spentTriggers;           ///< the one-off ones already offered, skipped at their ordinal
    bool permanent = false;
    bool delayed = false;
    bool extraTurnDelayed = false;
    QString delayedExecute;
    QString sourceName;
    QString sourceProviderId;
    QString sourceActiveFace;
    QString chosenName;  ///< the name the Effect keeps (EffectStatic::chosenName), read by a line as `NamedCard`
    QString chosenColor; ///< the colour it keeps, read as `ChosenColor`
};

/// The card with identity @p card (an object, not an id) in any zone of a live player, or nullptr.
Server_Card *findCardByObject(Server_Game *game, const Server_Card *card);
/// The live card in any player's zone whose stable serial is @p serial, or null. A conceded player's zones are
/// searched only when @p includeConceded is set.
Server_Card *findCardBySerial(Server_Game *game, quintptr serial, bool includeConceded = false);
/// For the commander lookups only: like findCardBySerial (conceded players included), but also finds a card merged
/// under another or stashed on one, which is out of every zone yet still the commander (CR 903.3). Never use it for a
/// card that must be in a zone.
Server_Card *findCommanderBySerial(Server_Game *game, quintptr serial);

/// #4660: the live card @p entry names as its source: by sourceSerial once known, else (not yet recorded) by the
/// sourceCard address while it is still in a zone. Null once the source is gone, even if a new card took its address.
Server_Card *findEffectSource(Server_Game *game, const EffectStatic &entry);
/// Whether @p card is @p entry's source: by serial when known, else by the sourceCard address.
bool isEffectSource(const EffectStatic &entry, const Server_Card *card);
/// Whether @p card is the card @p object remembers: by serial when recorded, else by the address.
bool isRememberedCard(const RememberedObject &object, const Server_Card *card);

/// The effects with triggers whose controller and source card are still there and whose script still has every
/// trigger SVar. Offered by offerTriggers() while they last.
QList<EffectTriggerSource> effectTriggerSources(Server_Game *game, const rules::CardScriptLibrary &library);

/// An active effect with replacement lines (FX-REPL), its card and script resolved.
struct EffectReplacementSource
{
    Server_Player *controller = nullptr;
    const Server_Card *card = nullptr;     ///< the card whose script holds the lines (not on the battlefield)
    const rules::CardFace *face = nullptr; ///< its face
    QList<rules::ScriptAbility> lines;     ///< the replacement lines, parsed
    /// Parallel to @ref lines: whether the damage source / damaged card must be one of @ref remembered.
    QList<QPair<bool, bool>> needsRemembered;
    QList<const Server_Card *> remembered; ///< the remembered cards still where they were
    CopyOriginPtr leftCopyOrigin;          ///< EffectStatic::leftCopyOrigin
    /// CE5: parallel to @ref lines: whether the damage source / damaged card must be one of @ref imprinted.
    QList<QPair<bool, bool>> needsImprinted;
    QList<const Server_Card *> imprinted; ///< the imprinted cards still where they were
    /// F3-12: parallel to @ref lines: a `Moved` line whose `ValidCard$` is `.IsRemembered` (the moving card is judged
    /// against @ref remembered).
    QList<bool> needsRememberedCard;
    QList<int> rememberedPlayers; ///< F3-12: the remembered players still in the game, as EffectStaticSource has them
    std::optional<int> chosenNumber; ///< `SetChosenNumber$`: read by a line as `Count$ChosenNumber`
    QString chosenColor;             ///< the spell's chosen colour, read by a line as `ChosenColor`
    QString chosenName;              ///< the spell's chosen name, read by a line as `NamedCard`
    int effectId = -1;               ///< RX1: the EffectStatic this came from (what a once-only line retires)
    /// RX1: parallel to @ref lines: a once-only prevention line (`ReplaceWith` ending in the self-exile tail): the
    /// effect is used up when the line prevents damage.
    QList<bool> retiresEffect;
    /// RX2: parallel to @ref lines: the once-only line also gives its controller life equal to the damage prevented.
    QList<bool> gainsLife;
    /// Parallel to @ref lines: a `GainLife` prevention that applies only to the players in @ref rememberedPlayers.
    QList<bool> needsRememberedPlayer;
    /// t8-459: parallel to @ref lines: (the source must not be in @ref remembered, the source's controller must be
    /// in @ref rememberedPlayers).
    QList<QPair<bool, bool>> needsSourceForm;
    /// Parallel to @ref lines: the damaged player, or the damaged permanent's controller, must be in
    /// @ref rememberedPlayers (@ref rules::EffectReplacementLine::targetOrControllerRemembered).
    QList<bool> needsTargetController;
    /// How many cards the effect stored, present or not: a once-only `Moved` line is applied only when it is one.
    int rememberedCount = 0;
};

/// F3-12: what a permanent's own replacement line reads as remembered: the cards it stored that are still the objects
/// stored, its stored players, and whether the memory is known. Unknown (@ref known false) means nothing automated
/// wrote it or a write was missed, which a reader must refuse on, never read as an empty set.
struct PermanentMemory
{
    QList<const Server_Card *> cards;
    QList<int> players;
    bool known = false;
};
PermanentMemory permanentMemoryOf(const Server_Card *permanent);

/// The effects with replacement lines whose controller and source card are still there and whose script still has
/// every SVar. Read by the move verdict beside the permanents' own replacement lines.
QList<EffectReplacementSource> effectReplacementSources(Server_Game *game, const rules::CardScriptLibrary &library);

/// web#856: one active effect of the game state, as typed fields and as the text stock clients show.
struct EffectStaticLine
{
    EffectStaticInfo info;
    QString text;
};
/// The lines of effectDescriptions with their typed form (Event_GameStateChanged.effect_static_details), same order.
QList<EffectStaticLine> effectStaticLines(Server_Game *game, const rules::CardScriptLibrary &library);

/// The text shown for each active effect in the game state: statics and triggers alike.
QStringList effectDescriptions(Server_Game *game, const rules::CardScriptLibrary &library);

/// The card with @p cardId in any zone of the live player @p playerId, or nullptr.
Server_Card *findCardInAnyZone(Server_Game *game, int playerId, int cardId);

/// The game's effect statics whose controller and source card are still there and whose script still has the SVar.
/// Entries that can't be resolved are skipped (they are pruned by Server_Game::recomputeStatics).
QList<EffectStaticSource> effectStaticSources(Server_Game *game, const rules::CardScriptLibrary &library);

/// EFFECT-ABILITIES: one activated ability an Effect carries on its emblem card.
struct EffectAbilitySource
{
    const rules::CardFace *face = nullptr; ///< the source card's face: its SVars hold @ref svar
    QString svar;                          ///< the `Abilities$` name
    rules::ScriptAbility line;             ///< the parsed `AB$` line
    int effectId = -1;                     ///< the EffectStatic that carries it (the activation key names it)
};

/// The abilities of the Effect whose emblem card is @p emblem, from the source card's script. Empty when @p emblem is
/// not an effect's card, the effect ended, or its script no longer has the SVar.
QList<EffectAbilitySource>
effectAbilitiesOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *emblem);

/// Whether @p card is the emblem card an Effect's carried abilities live on (its @ref EffectStatic::emblemCardId).
bool isEffectEmblemCard(Server_Game *game, const Server_Card *card);

/// The undo step that puts the ended effect @p entry back at @p index of the effect list, as it was when it ended.
/// Whoever removes an effect inside a resolve records it, so the undo of that resolve gets the effect back.
ResolveUndoStep effectEndedStep(Server_Game *game, const EffectStatic &entry, int index);

/// T8-848: whether a face-up permanent carries a `Mode$ WitherDamage` static (Everlasting Torment): all damage is dealt
/// as though its source had wither (CR 702.80), so a creature it hurts gets -1/-1 counters instead of marked damage.
bool witherDamageActive(Server_Game *game, const rules::CardScriptLibrary &library);

} // namespace serverrules

#endif
