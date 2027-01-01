#ifndef SERVER_CARD_EFFECTS_H
#define SERVER_CARD_EFFECTS_H

#include "effect_duration.h"
#include "remembered_object.h"
#include "server_arrow.h"
#include "server_card.h"
#include "server_prompt.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <libcockatrice/protocol/pb/color.pb.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>
#include <vector>

namespace gamestate
{
struct GameStateDelta;
struct GameStateSnapshot;
} // namespace gamestate

namespace rules
{
class CountExpr;
struct CardFacts;
} // namespace rules

class CombatState;
struct CombatAdvance;
struct CombatPlace;
class GameEventStorage;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;
class Response_ValidTargets;

namespace rules
{
class CardScriptLibrary;
}

struct ControlEffect;
struct EffectStatic;
struct LeftEffects;

/// Snapshot of a card's battlefield or stack state captured before a resolve moves/destroys it.
struct ResolveSnapshotCard
{
    int playerId = -1;    ///< controller whose battlefield (or stack) the card left
    int ownerId = -1;     ///< owner whose destination zone received the card
    int cardId = -1;      ///< card id before the resolve moved it (for attachment correlation)
    int movedCardId = -1; ///< card id in owner's destination zone after the resolve moved it
    QString destinationZone;
    int destinationX = 0; ///< library position (0 = top, -1 = bottom) when destinationZone is deck
    bool wasToken = false;
    /// A token's object, null once it is deleted (so another card made at its address is not taken for it, #4660):
    /// only compared, to find what still names it when undo makes it again.
    QPointer<QObject> tokenObject;
    /// The token object's stable serial, so a new object made by undo can take over its identity.
    quintptr tokenSerial = 0;
    /// An offered trigger token (see Server_Card::isOfferedTrigger): its index in the source face's triggers, the
    /// source's id and the player whose battlefield it was on, so undo can restore the marker.
    int offeredTrigger = -1;
    QString offeredTriggerSvar;
    /// The offer's whole TriggerEventRecord (every Triggered* field, S2 included), put back by undo.
    TriggerEventRecord offeredEvent;
    /// SPAWNER-REF: the spawning trigger's record (Server_Card::getSpawnerEvent) and whether it was set, put back by
    /// undo with the rest of the offer.
    TriggerEventRecord spawnerEvent;
    bool spawnerEventSet = false;
    bool offeredCantCopy = false; ///< CR 113.7a: the token's CantCopy$ latch
    int offeredAbility = -1;      ///< an activated-ability token: the `A:` index on the source face (see Server_Card)
    int offeredTriggerSourceId = -1;
    int offeredTriggerSourcePlayerId = -1;
    /// KW-SUSPEND: the zone the offer's source sat in (empty: the battlefield). A source outside the battlefield (a
    /// suspended card in exile) is looked up there, under the id it has again once a later move of it is undone.
    QString offeredTriggerSourceZone;
    /// The card's CardRulesState when captured (Server_Card::snapshotRules); undo puts back what
    /// CardRulesState::restore says. activeFace, summoningSick and damage below are the copies restoreCardState
    /// re-sends.
    CardRulesState rules;
    QString name;
    QString activeFace; ///< the face showing (Server_Card::getActiveFace), restored by undo
    QString providerId;
    int x = 0;
    int y = 0;
    bool faceDown = false;
    bool tapped = false;
    bool attacking = false;
    bool doesntUntap = false;
    bool summoningSick = false;
    int damage = 0; ///< damage marked before the resolve
    QString color;
    QString pt;
    QString basePT;           ///< the base automated P/T computes from (Server_Card::getBasePT)
    bool ptOverride = false;  ///< the player set P/T by hand, so the server leaves it alone
    int manualPowerDelta = 0; ///< #1212: the player's P/T edits on top of the automated P/T
    int manualToughnessDelta = 0;
    QString annotation;
    QMap<int, int> counters;
    QMap<int, QString> counterTypes; ///< names of the named counters, by id
    QString tokenScript;             ///< token script the token was made from, so it stays typed
    QString tokenTypes;              ///< its type line, sent with tokenScript
    int attachPlayerId = -1;
    QString attachZone;
    int attachCardId = -1;
    /// #3012: the control effects on the permanent when it left the battlefield, put back on the returned card.
    std::shared_ptr<const QList<ControlEffect>> controlEffects;
    int controlNextMoment = 0; ///< Server_Game::controlNextMoment then
    /// #3617: the combat the permanent was in when it left the battlefield (null: none), for combat::putBack.
    std::shared_ptr<const CombatPlace> combatPlace;
    /// #3563: the temporary effects and duties that go with it (left_effects.h).
    std::shared_ptr<const LeftEffects> leftEffects;
};

/// A power/toughness change and keywords that a Pump or PumpAll gave one permanent until end of turn.
/// Kept by Server_Game, never in the card, so a card changing zones or the turn ending drops it cleanly.
struct EndOfTurnBuff
{
    /// The battlefield the permanent is on and its id there (card id -1: the buff is on the player).
    int targetPlayerId = -1;
    int targetCardId = -1;
    /// S5-1: the permanent itself (a Server_Card) and its zone-change count, recorded while it moves off that
    /// battlefield (Server_Game::pruneEotBuffsOf; -1: not moving). followBuffTargets then points the buff at the
    /// battlefield the same object is on now, or ends it when the object is gone or changed zones (CR 400.7).
    QPointer<QObject> targetCard;
    int targetZoneChanges = -1;
    /// Stable serial of the target permanent (0: not recorded): follows a token made again by undo.
    quintptr targetSerial = 0;
    /// The buff describes the face-down permanent only (`FaceDownSetType$`): it ends when it is turned face up.
    bool whileFaceDown = false;
    /// KEPT-IN-EXILE (t8-507): a buff on a card kept outside the battlefield (exile) holds the card's zone-change
    /// count here, and @ref targetCard holds the card itself; Server_Game::recomputeStatics keeps the buff while it is
    /// the same object and ends it when it next changes zones (CR 400.7). -1: the buff is not kept that way (a
    /// battlefield or perpetual one).
    int keptOnZoneChanges = -1;
    /// True when the buff started on a spell on the stack. It goes with the spell onto the battlefield (CR 400.7a,
    /// keptOnZoneChanges then -1) and back if that resolve is undone; stays true there (Server_Game::holdStackBuffs).
    bool keptFromStack = false;
    /// S5-1: where the permanent was before it first changed hands under this buff, which is how the undo step of the
    /// effect names it (-1: it never did).
    int recordedPlayerId = -1;
    int recordedCardId = -1;
    int addPower = 0;
    int addToughness = 0;
    QStringList addKeywords;
    /// Keywords that count only on the holder's controller's turn (`Condition$ PlayerTurn`); read by eotKeywordsOf.
    QStringList controllerTurnKeywords;
    /// API-SMALL-1: Debuff. Keywords the permanent loses (combatKeywordsOf drops them after every grant); lapses with
    /// the buff (end of turn, or the `duration`).
    QStringList removeKeywords;
    /// `AnimateAll | CantHaveKeyword$`: keywords the permanent can't have while the buff stands; they go after every
    /// grant whatever its timestamp (also listed in removeKeywords).
    QStringList cantHaveKeywords;
    /// `Animate | RemoveAllAbilities$ True`: the permanent has no abilities while the buff stands (abilityLossOf reads
    /// it like a `RemoveAllAbilities$` static stamped with `timestamp`).
    bool removeAllAbilities = false;
    /// M5c: an Animate's `RemoveThisAbility$ True`: the activated ability at this index of the source's face is not
    /// usable while the buff stands (-1: none). Undo removes the buff, so the ability comes back.
    int removedAbilityIndex = -1;
    /// M5c: an Animate's `RevertCost$`: what may be paid to end the animation early. Kept for the UI/summary; the
    /// payment is made by hand.
    QString revertCost;
    /// M5c: an Animate's `Keywords$ Enchant:<selector>`: the enchant restriction the animated Aura attaches by.
    QStringList enchantKeywords;
    /// An Animate's `RemoveKeywords$ Enchant:<selector>`: printed enchant restrictions the animated Aura loses.
    QStringList removeEnchantKeywords;
    /// API-SMALL-1: Goad. The player who goaded the permanent (-1: not a goad). It must attack each combat if able and
    /// attack a player other than this one if able; the buff lapses when that player's next turn begins
    /// (`duration` ends with that player's turn).
    int goadedBy = -1;
    /// API-SMALL-4: Detain. The player who detained the permanent (-1: not a detain). It can't attack or block and its
    /// activated abilities can't be activated until that player's next turn (`duration` ends with that player's turn).
    int detainedBy = -1;
    /// Encore: the permanent attacks this player this turn if able (-1: not a must-attack-player buff). Advisory like
    /// goad: combatRestrictionIssues reports an attack on anyone else, or none. Lapses with the buff (end of turn).
    int mustAttackPlayerId = -1;
    /// COMBAT-REQS: MustBlock. The permanent blocks this attacker (player id, card id) this turn if able; -1: not a
    /// must-block buff. Advisory like goad: combatRestrictionIssues reports a blocker that doesn't meet it.
    int mustBlockAttackerPlayerId = -1;
    int mustBlockAttackerCardId = -1;
    /// S5-1: the same four for the attacker. The card id is kOffBattlefield once it is a new object.
    QPointer<QObject> mustBlockAttackerCard;
    int mustBlockAttackerZoneChanges = -1;
    quintptr mustBlockAttackerSerial = 0;
    int recordedAttackerPlayerId = -1;
    int recordedAttackerCardId = -1;
    /// COMBAT-REQS: a Pump's `CanBlockAny$ True`: the permanent may block any number of creatures this turn
    /// (blockCapacity reads it like a `CanBlockAny$` static).
    bool canBlockAny = false;
    /// A Pump's `CanBlockAmount$ N`: the permanent may block N additional creatures this turn (blockCapacity adds
    /// it to the base one; several buffs add up).
    int canBlockExtra = 0;
    /// API-SMALL-1: Fog. All combat damage this turn is prevented. A game-wide buff (card id -1, keyed to the player
    /// whose effect made it), ended with the other buffs at the turn's end.
    bool combatFog = false;
    QString sourceName;
    /// REPL-S4: a damage prevention shield: the next this much damage dealt to the permanent this turn is prevented
    /// (PreventDamage; "All" is a very large number). 0 for every other buff.
    int preventAmount = 0;
    static constexpr int kPreventAll = 1000000; ///< preventAmount of a shield that prevents all damage
    /// CHOOSESOURCE-PREVENT: a shield that stops only damage dealt by one chosen source (-1: any source): the source's
    /// controller / card id and the zone-change count it had when chosen (a card that moved is another object).
    int preventSourcePlayerId = -1;
    int preventSourceCardId = -1;
    int preventSourceZoneChanges = -1;
    /// CHOOSESOURCE-PREVENT: the shield ends after it prevented one damage event, whatever its amount.
    bool preventOnce = false;
    /// `CombatDamage$ True`: the shield stops combat damage only (Server_Game::combatDamageStep).
    bool preventCombatOnly = false;
    /// CHOOSESOURCE-PREVENT: the shield stops the chosen source's damage to any victim, not only to the permanent or
    /// player it was keyed to (a line with no `ValidTarget$`). The key fields still say who made it, for undo/display.
    bool preventAnyVictim = false;
    /// A once-only shield with no victim filter has stopped damage in the damage event under way: it covers the rest of
    /// that event's victims and is retired when the event ends (effectsupport::retireSpentPreventShields).
    bool preventSpent = false;
    /// RX2: "you gain life equal to the damage prevented this way": the player who gains it (-1: nobody).
    int preventGainLifePlayerId = -1;
    /// Deflecting Palm: the damage the shield prevents is dealt to the controller of the damage's source instead.
    bool preventReflect = false;
    /// S5a: a `PreventionSubAbility$` the shield runs once it actually prevented damage, with `PreventedDamage` as
    /// its amount. The player the follow-up works for (life gain), or -1 for none.
    int preventFollowUpPlayerId = -1;
    /// S5a: the follow-up gains that player life equal to the damage prevented.
    bool preventFollowUpGainLife = false;
    /// S5a: the follow-up puts that many counters of this type on the shield's card (empty: none).
    QString preventFollowUpCounterType;
    [[nodiscard]] bool preventsOnlyFromSource() const
    {
        return preventSourceCardId >= 0;
    }
    /// DAMAGE-PARAMS: `ReplaceDyingDefined$`. If the permanent would die this turn it is exiled instead (a graveyard
    /// move from the battlefield becomes an exile move, see effectsupport::moveVerdict). Lapses with the other buffs.
    bool exileIfDies = false;
    /// If the permanent would leave the battlefield by an automated move, it is exiled instead
    /// (effectsupport::exiledIfLeaves). Set by a ChangeZone StaticEffect$'s granted replacement.
    bool exileIfLeaves = false;
    /// An Animate-granted "doesn't untap during your untap step while it has a <type> counter" line (Glyph of
    /// Delusion): the counter type that holds the permanent through its controller's untap step. Empty: none.
    QString untapHeldCounter;
    /// An Animate-granted can't-lose / can't-win shield (The Book of Exalted Deeds): the permanent's controller can't
    /// lose the game and their opponents can't win it while the buff lasts.
    bool cantLoseShield = false;
    bool regenShield = false; ///< a regeneration shield: the next destruction this turn is replaced (MASS-S5)
    /// t8-488: a shield from `Regenerate | RegenerationAbility$ <SVar>`: the follow-up's SVar name, the face it is
    /// read from, the player it works for and the card that holds the script (the source permanent, or the spell's
    /// card). Empty svar: a plain shield. The follow-up runs when the shield is used, after the destroy finishes.
    QString regenFollowUpSvar;
    QString regenFollowUpFace;
    int regenFollowUpCasterId = -1;
    QPointer<QObject> regenFollowUpSource;
    /// ANIM-S1b: Animate. The permanent becomes a creature (or has these types added) with this base power and
    /// toughness (layer 7b, before statics and counters). Later buffs win over earlier ones.
    bool setsPT = false;
    /// Which sides `setsPT` sets (a one-stat Animate leaves the other side to the printed number and the statics).
    bool setsPower = true;
    bool setsToughness = true;
    int setPower = 0;
    int setToughness = 0;
    /// A6: a `staticAbilities$` line's `SetPower$ X` / `SetToughness$ X` count. The expression is kept instead of the
    /// number: recomputePtStatics reads it against the board on every pass, so it follows the board and lapses with the
    /// buff. `liveCda` is a characteristic-defining line (layer 7a: another base P/T setter beats it).
    bool livePower = false;
    bool liveToughness = false;
    bool liveCda = false;
    /// A `staticAbilities$` `AddPower$ X` / `AddToughness$ X` count (layer 7c): read against the board on every pass.
    std::shared_ptr<const rules::CountExpr> liveAddPowerExpr;
    std::shared_ptr<const rules::CountExpr> liveAddToughnessExpr;
    std::shared_ptr<const rules::CountExpr> livePowerExpr;
    std::shared_ptr<const rules::CountExpr> liveToughnessExpr;
    QStringList addTypes; ///< card types and subtypes the animation adds ("Creature", "Elemental")
    /// ANIM-POLISH: layer 4 removals (`RemoveCardTypes$`, `RemoveSubTypes$`, `RemoveCreatureTypes$`), applied before
    /// this buff's `addTypes`, and layer 5 colours: `colors` replaces the permanent's colours when `overwriteColors`,
    /// else is added to them. `changesColors` is true when the Animate had `Colors$` (an empty `colors` then means
    /// colourless).
    bool removeCardTypes = false;
    bool removeSubTypes = false;
    bool removeCreatureTypes = false;
    /// ANIM-SPEC-KEYS: `RemoveTypes$ A,B` from an Animate: exactly the named types go (layer 4) before `addTypes`.
    QStringList removeTypes;
    /// CONT-GRANTS-4: `RemoveLandTypes$` (land subtypes go, layer 4) and `AddAllCreatureTypes$` (the permanent is every
    /// creature type, read as a changeling by the selectors). `chosenType` is a transient plan-time flag: the source's
    /// chosen type is appended to `addTypes` when the Animate resolves (the buff that is stored never carries it).
    bool removeLandTypes = false;
    bool allCreatureTypes = false;
    bool chosenType = false;
    bool changesColors = false;
    bool overwriteColors = false;
    QStringList colors;
    /// NAME-IN-EFFECT: an Animate's `Name$`: the permanent has this name while the buff stands. When several buffs set
    /// one, the latest (by timestamp) wins; serverrules::nameInEffect reads it for name checks and the legend rule,
    /// never for a script lookup (that keeps the card's own getName()).
    QString newName;
    /// DURATION-RECORD: how long the buff lasts: until the turn ends (default), Permanent (`Duration$ Permanent`: kept
    /// past the turn's end until the permanent leaves the battlefield), until a player's next turn begins
    /// (`UntilYourNextTurn`, goad, detain), until the combat phase ends (`UntilEndOfCombat`), Perpetual (follows a
    /// card through every zone; Server_Game::recomputeStatics points targetPlayerId/targetCardId at it while it is on a
    /// battlefield and at kOffBattlefield otherwise), and/or while a source permanent stays (`UntilUntaps`,
    /// `AsLongAsControl`, `AsLongAsInPlay`: the buff ends in Server_Game::recomputeStatics once the source leaves,
    /// changes hands or untaps, as the source fields ask).
    serverrules::Duration duration;
    /// ANIM-TRIG: an Animate with `Triggers$`: the SVars of the trigger lines (held by the face named `sourceName`, the
    /// card that granted them) the permanent has until the buff ends. Offered like its printed triggers.
    QStringList addTriggers;
    /// CONT-GRANTS-5: an Animate with `Abilities$`: the SVars of the activated lines (held by the face named
    /// `sourceName`) the permanent has until the buff ends; grantedAbilitiesOf reads them while the buff stands.
    QStringList addAbilities;
    /// AG2: an Animate with a combat-mode or CantRegenerate `staticAbilities$` line: the SVars (held by the face named
    /// `sourceName`) of the statics the permanent has until the buff ends. The combat readers take them through
    /// StaticGrants::of, so undoing the resolve (which removes the buff) removes them too.
    QStringList addStatics;
    /// An Animate's `Replacements$` DamageDone line (Sokrates): the SVars (held by the face named `sourceName`) of the
    /// "prevent this creature's combat damage to a player and run a body" lines the permanent has until the buff ends.
    /// effectsupport::damageBody offers each as the permanent's own DamageBodyLine.
    QStringList addDamageLines;
    QString grantProviderId;
    /// TIMESTAMPS (CR 613.7): game timestamp when this buff was created (excluded from operator== so undo removes
    /// buffs by value).
    quint64 timestamp = 0;
    static constexpr int kOffBattlefield = -2;
    /// Whether @p o is on the same permanent (or player). Ids are never used twice, so the place it is at now and the
    /// one it was recorded under name the same object.
    bool sameSubjectAs(const EndOfTurnBuff &o) const
    {
        if (duration.card || o.duration.card) {
            return duration.card == o.duration.card;
        }
        return (targetPlayerId == o.targetPlayerId && targetCardId == o.targetCardId) ||
               (recordedCardId >= 0 && recordedPlayerId == o.targetPlayerId && recordedCardId == o.targetCardId) ||
               (o.recordedCardId >= 0 && o.recordedPlayerId == targetPlayerId && o.recordedCardId == targetCardId);
    }
    /// The same for the attacker a must-block buff names.
    bool sameAttackerAs(const EndOfTurnBuff &o) const
    {
        return (mustBlockAttackerPlayerId == o.mustBlockAttackerPlayerId &&
                mustBlockAttackerCardId == o.mustBlockAttackerCardId) ||
               (recordedAttackerCardId >= 0 && recordedAttackerPlayerId == o.mustBlockAttackerPlayerId &&
                recordedAttackerCardId == o.mustBlockAttackerCardId) ||
               (o.recordedAttackerCardId >= 0 && o.recordedAttackerPlayerId == mustBlockAttackerPlayerId &&
                o.recordedAttackerCardId == mustBlockAttackerCardId);
    }
    /// "The same buff" for undo, which removes a buff by value: looser than field equality on purpose (no timestamp,
    /// the subject by sameSubjectAs), so it is not defaulted. Undo snapshots compare every field with
    /// rsame(EndOfTurnBuff) in game_state_rules.h instead.
    bool operator==(const EndOfTurnBuff &o) const
    {
        return sameSubjectAs(o) && addPower == o.addPower && addToughness == o.addToughness &&
               addKeywords == o.addKeywords && controllerTurnKeywords == o.controllerTurnKeywords &&
               removeKeywords == o.removeKeywords && cantHaveKeywords == o.cantHaveKeywords &&
               removeAllAbilities == o.removeAllAbilities && goadedBy == o.goadedBy && detainedBy == o.detainedBy &&
               mustAttackPlayerId == o.mustAttackPlayerId && sameAttackerAs(o) && canBlockAny == o.canBlockAny &&
               canBlockExtra == o.canBlockExtra && combatFog == o.combatFog && sourceName == o.sourceName &&
               regenShield == o.regenShield && exileIfDies == o.exileIfDies &&
               regenFollowUpSvar == o.regenFollowUpSvar && regenFollowUpFace == o.regenFollowUpFace &&
               regenFollowUpCasterId == o.regenFollowUpCasterId && regenFollowUpSource == o.regenFollowUpSource &&
               exileIfLeaves == o.exileIfLeaves && untapHeldCounter == o.untapHeldCounter &&
               cantLoseShield == o.cantLoseShield && preventAmount == o.preventAmount &&
               preventSourcePlayerId == o.preventSourcePlayerId && preventSourceCardId == o.preventSourceCardId &&
               preventSourceZoneChanges == o.preventSourceZoneChanges && preventOnce == o.preventOnce &&
               preventCombatOnly == o.preventCombatOnly && preventAnyVictim == o.preventAnyVictim &&
               preventSpent == o.preventSpent && preventGainLifePlayerId == o.preventGainLifePlayerId &&
               preventReflect == o.preventReflect && preventFollowUpPlayerId == o.preventFollowUpPlayerId &&
               preventFollowUpGainLife == o.preventFollowUpGainLife &&
               preventFollowUpCounterType == o.preventFollowUpCounterType && setsPT == o.setsPT &&
               setsPower == o.setsPower && setsToughness == o.setsToughness && setPower == o.setPower &&
               setToughness == o.setToughness && livePower == o.livePower && liveToughness == o.liveToughness &&
               liveCda == o.liveCda && liveAddPowerExpr == o.liveAddPowerExpr &&
               liveAddToughnessExpr == o.liveAddToughnessExpr && livePowerExpr == o.livePowerExpr &&
               liveToughnessExpr == o.liveToughnessExpr && addTypes == o.addTypes && duration == o.duration &&
               addTriggers == o.addTriggers && addAbilities == o.addAbilities && addStatics == o.addStatics &&
               addDamageLines == o.addDamageLines && grantProviderId == o.grantProviderId &&
               removeCardTypes == o.removeCardTypes && removeSubTypes == o.removeSubTypes &&
               removeCreatureTypes == o.removeCreatureTypes && removeLandTypes == o.removeLandTypes &&
               removeTypes == o.removeTypes && allCreatureTypes == o.allCreatureTypes &&
               removedAbilityIndex == o.removedAbilityIndex && revertCost == o.revertCost &&
               enchantKeywords == o.enchantKeywords && removeEnchantKeywords == o.removeEnchantKeywords &&
               changesColors == o.changesColors && overwriteColors == o.overwriteColors && colors == o.colors &&
               newName == o.newName && whileFaceDown == o.whileFaceDown &&
               // A spell's buff is kept or not as the card moves: the undo step must still name it.
               keptFromStack == o.keptFromStack && (keptFromStack || keptOnZoneChanges == o.keptOnZoneChanges);
    }
};

/// S5-1: points each buff whose permanent (or must-block attacker) moved since the last call at the battlefield that
/// object is on now, and drops the ones whose permanent is gone or a new object (CR 400.7). A perpetual buff follows
/// its card through every zone.
void followBuffTargets(QList<EndOfTurnBuff> &buffs);

/// An attachment on a permanent that stayed on the battlefield when its parent was destroyed.
struct ResolveDetachedAttachment
{
    int attachedPlayerId = -1;
    int attachedCardId = -1;
    int parentPlayerId = -1;
    int parentCardId = -1;
    bool bestowed = false; ///< KW-BESTOW: unattaching ends the bestow; undo marks it again
};

/// An arrow the caster drew from a spell, kept so undo can draw it again when the spell comes back to the stack.
struct ResolveArrowSnapshot
{
    int id = -1;
    int startPlayerId = -1; ///< whose arrow it is (the player who drew it); -1: the player the record is about
    int targetPlayerId = -1;
    QString targetZone; ///< empty: the arrow points at a player
    int targetCardId = -1;
    color arrowColor;
    int phaseCreated = 0;
    int phaseDeleted = 0;
    int drawnLegality = 0;       ///< Server_Arrow::DrawnLegality, as an int (FIZZLE-SINGLE-TARGET)
    quint64 drawnLegalLinks = 0; ///< Server_Arrow::getDrawnLegalLinks() (which targeted links accepted it when drawn)
};

/// One reversible step performed during CardEffectResolver::resolve().
struct ResolveUndoStep
{
    enum Kind
    {
        Draw,
        Life,
        LeaveBattlefield,
        Mill,
        Handler, ///< recorded by the EffectHandler of family `handler` (effect_handler.h), which undoes it
        Designation,
        Damage,      ///< damage marked on a creature that stayed (cardId, delta)
        CardCounter, ///< a counter put on, removed from or lost by a permanent (cardId, counterId, counterType, delta)
        CreateTokens,
        Discard, ///< cards moved from playerId's hand to their graveyard (discardedCardIds)
        EotBuff,
        CounterSpell, ///< a spell countered off the stack (countered, counteredStackIndex, counteredGlobalIndex)
        Counter,      ///< a player counter, commander damage and poison included (playerId, counterId, delta)
        MillExile,    ///< Mill whose cards a graveyard redirect sent to playerId's exile (milledCardIds)
        DayTime,      ///< day/night changed by a resolve or as a permanent entered (dayTimeBefore, dayTimeAfter)
        EnterHaste,   ///< KW-RIOT: the permanent entered with haste by its choice; undo clears it (cardId, playerId)
        TributePaid,  ///< KW-TRIBUTE: the opponent paid tribute as the permanent entered; undo clears it (cardId,
                      ///< playerId)
        Renowned,     ///< KW-RENOWN: the creature became renowned; undo clears it (cardId on playerId's battlefield)
    } kind = Draw;
    int playerId = -1;
    int lifeDelta = 0;
    int cardId = -1;             ///< Damage, CardCounter, Tap: the permanent on playerId's battlefield
    int counterId = 0;           ///< CardCounter, Counter
    bool counterIdExact = false; ///< CardCounter: undo restores under counterId itself, not the id the name resolves to
    QString counterType;         ///< CardCounter: the name the counter had, empty for an unnamed one
    /// CardCounter: KW-SUSPEND: the zone of a card that is not a permanent (a suspended card in exile); empty is the
    /// battlefield.
    QString counterZone;
    bool noLifeMirror = false; ///< Counter: a commander damage counter changed without the life mirror (infect)
    int delta = 0;         ///< Damage: damage added; CardCounter: change in the counter (negative when it was lowered);
                           ///< Counter: change of playerId's counter
    int dayTimeBefore = 0; ///< DayTime: Server_Game::DayTime before the resolve, as an int
    int dayTimeAfter = 0;  ///< DayTime: Server_Game::DayTime the resolve set, as an int
    QList<int> drawnCardIds;
    QList<int> milledCardIds;  ///< Mill, MillExile: ids where they went, in the order they were milled (top first)
    bool tappedBefore = false; ///< Tap: its state before the resolve (it changed to the opposite)
    int designation = 0;       ///< Designation: a Command_SetDesignation::Designation value
    int previousHolder = -1;   ///< Designation: who held it before; playerId is the new holder
    QList<ResolveSnapshotCard> leftBattlefield;
    QList<ResolveDetachedAttachment> detachedAttachments;
    QList<int> createdTokenIds;      ///< CreateTokens: ids on the caster's battlefield
    QList<int> discardedCardIds;     ///< Discard: ids in the graveyard, in the order they were discarded
    QList<EndOfTurnBuff> addedBuffs; ///< EotBuff: the exact buffs this resolve added
    QList<EndOfTurnBuff> endedBuffs; ///< Handler "SetState": the face-down types that ended as it turned face up
    /// CounterSpell: the countered card as it was on playerId's stack (destinationZone says where it went), its
    /// slot in that stack and in the game-wide stack order, so undo can put it back where it was.
    ResolveSnapshotCard countered;
    int counteredStackIndex = 0;
    int counteredGlobalIndex = -1;
    /// CounterSpell: the targeting arrows the countered card had on the stack, drawn again by undo (the move
    /// deleted them).
    QList<ResolveArrowSnapshot> counteredArrows;
    /// Handler: the family of the EffectHandler that recorded the step, and anything it needs beyond the
    /// fields above.
    QString handler;
    QVariantMap data;
    std::shared_ptr<CombatState>
        combatBefore; ///< Handler "Regenerate": the combat as it was before the creature left it
    /// CreateTokens: trigger offers (player id, card id of the stack token) made by the tokens' blocks; undo
    /// removes the ones still on a stack.
    QList<QPair<int, int>> blockOffers;
    /// CombatBlock: the block records the effect added to the turn's history; undo takes them back.
    std::shared_ptr<const rules::TurnHistory> blocksAdded;
};

/// Where a permanent sat on a battlefield. Cards that stay on the battlefield slide to fill the gap a leaving card
/// makes, so undo has to put them back too.
struct ResolveTableSlot
{
    int playerId = -1;
    int cardId = -1;
    int x = 0;
    int y = 0;
};

/// One ResolvedLimit$ use counted on a watcher when its trigger resolved; undo gives it back.
struct ResolvedLimitUse
{
    int playerId = -1;
    QString zone;
    int cardId = -1;
    int key = 0;
    int epoch = -1;
};

/// t8-488: a `RegenerationAbility$` follow-up of a regeneration shield that was used. It runs after the destroy (or
/// the damage deal) that spent the shield has finished, never inside its loop, with the regenerated permanent bound
/// as the script's `ReplacedCard` (read as `Remembered`) and its controller as `ReplacedPlayer`.
struct RegenFollowUp
{
    int playerId = -1; ///< the battlefield the regenerated permanent is on
    int cardId = -1;   ///< the regenerated permanent
    int casterId = -1; ///< the player the shield's follow-up works for
    /// The card holding the follow-up script (a permanent, or the spell's card wherever it went), if the same object.
    QPointer<QObject> sourceCard;
    QString sourceName; ///< its name, for the library lookup when the object is gone
    QString face;       ///< the face the SVar is read from (empty: the front face)
    QString svar;       ///< the SVar holding the follow-up script
};

/// #3541: a card a running effect stopped remembering, and its place in the effect's remembered set.
struct DroppedObject
{
    int effectId = -1;
    int index = 0;
    RememberedObject object;
};

/// Complete record of a single resolved spell so Command_UndoResolve can reverse it as a unit.
/// A CombatDamage record is the same kind of unit for one combat damage deal: casterPlayerId is the active
/// player (who may undo it), spellName is "Combat damage", and the steps are Life, Counter, Damage and (for the
/// creatures that died) one LeaveBattlefield step.
struct ResolveRecord
{
    enum Kind
    {
        Spell,
        CombatDamage,
        /// A command that pushed no record of its own: undo applies `delta` (the reverse of what it changed).
        Snapshot,
    } kind = Spell;
    /// Every record keeps the command's reverse delta (game_state_snapshot.h): Snapshot entries from their start, and
    /// records with hand-written steps so undo can put back what no step noted after the steps ran.
    std::shared_ptr<const gamestate::GameStateDelta> delta;
    /// The game as it was before the command that made this record, carried while a prompt waits on its answer so the
    /// record's delta spans all of its segments. Cleared once the record's delta is attached.
    std::shared_ptr<const gamestate::GameStateSnapshot> beforeCapture;
    int combatStepBefore = 0;                     ///< CombatDamage: CombatState damage step before the deal
    int combatStepAfter = 0;                      ///< CombatDamage: and after it
    QSet<QPair<int, int>> dealtFirstStrikeBefore; ///< CombatDamage: CombatState::getDealtFirstStrike() before the deal
    /// CombatDamage: the whole combat before the deal, so undo can put back attackers and blockers that died
    std::shared_ptr<const CombatState> combatBefore;
    /// CombatDamage: what the automatic step changes after the deal did (COMBAT-UNDO); null until one happened.
    std::shared_ptr<CombatAdvance> advance;
    /// Triggers one event fired together share a group id (0: not grouped) and the group's size, so a client can show
    /// one history line with a count. Each trigger is still its own entry and can be undone alone.
    int groupId = 0;
    int groupSize = 1;
    /// A server step entry (system actor, casterPlayerId -1): a rewind point at the start of a step. Not counted toward
    /// the history cap; kept for the current and the previous turn.
    bool step = false;
    int activePlayerId = -1; ///< whose turn it was when the entry was made
    int casterPlayerId = -1;
    /// The player whose stack zone held the token that resolved when it differs from the ability's controller
    /// (`OptionalDecider$`): undo puts the token back on that stack. -1: the caster's stack.
    int stackOwnerPlayerId = -1;
    int resolvedById = -1; ///< OPPONENT-RESOLVES: who pressed Resolve when it wasn't the caster
    int id = -1;           ///< stable id from the game's counter, set when pushed (Server_Game::pushResolveRecord)
    int turn = 0;          ///< turn number when it resolved
    int phase = -1;        ///< phase when it resolved
    /// The record has no spell on the stack to put back: a state-based action, a trigger or other server-made
    /// resolve, a paused resolve, or a mana ability. A state-based action's owner (casterPlayerId) is the caster of
    /// the resolve the command finished, else the command's player while they are still in the game, else the
    /// controller of the first card that died.
    bool noSpell = false;
    QString undoBlockedBy; ///< non-empty: it can't be undone exactly, so undo is refused with this reason
    int spellCardId = -1;
    QString spellName;
    /// The spell was face down when it resolved, so spellName is its real name and is shown only to its controller
    /// and a judge (CR 708.6); everyone else sees "a face-down spell".
    bool spellNameHidden = false;
    /// The one card this entry is about, for the client's art (empty: several cards, or none). Hidden from the viewers
    /// spellNameHidden hides the name from. Snapshot entries and spells fill it.
    QString entryCardName;
    QString entryCardProviderId;
    bool spellWasToken = false;
    /// A handler put the spell on the battlefield itself (EffectPlan::placesSpell), so it is not in the graveyard.
    bool spellPlaced = false;
    /// Where the resolved spell went when a graveyard redirect sent it elsewhere (empty: the graveyard), and its
    /// card id there.
    QString spellZone;
    int spellMovedCardId = -1;
    int spellOwnerPlayerId = -1; ///< whose zone the spell went to when it is not the caster's own card (else -1)
    int originalStackIndex = 0;
    int globalStackIndex = -1; ///< slot in the game-wide stack order, bottom to top; -1 if unknown
    ResolveSnapshotCard spellSnapshot;
    /// G1b: the earlier resolves of one resolve-N / resolve-all command, oldest first, folded into the record of the
    /// last one (see Server_Game::foldResolveRecords). Undo takes this record back, then each member newest first.
    std::vector<ResolveRecord> members;
    /// G1a: the resolved offer stood for a group and stays on the stack for the next member (spellWasToken is false
    /// then). groupMember is the member this resolve took; undo puts it back at the front of the group's queue, or
    /// makes the token again from spellSnapshot when the group is gone.
    bool spellGroupAdvanced = false;
    OfferedMember groupMember;
    QList<ResolveTableSlot> tableSlots; ///< every battlefield slot before the command, put back by undo
    int spellVanishedTargets = 0; ///< targets that left while the spell waited (FIZZLE-SINGLE-TARGET), put back by undo
    QList<VanishedTarget> spellVanishedFacts; ///< what each of them was, put back with the count
    bool spellBestowed = false;               ///< KW-BESTOW: the spell was bestowed; undo marks it again
    QList<ResolveArrowSnapshot> spellArrows;  ///< the targeting arrows the spell had on the stack, drawn again by undo
    QList<ResolveUndoStep> steps;
    /// t8-488: the shield follow-ups queued while the steps ran, drained once they finish (not kept for undo: their
    /// own undo steps are in `steps`).
    QList<RegenFollowUp> regenFollowUps;
    /// #3076: effects that ended because this resolve moved a card they watch (`ExileOnMoved$`); undo puts them back on
    /// the returned card.
    struct EndedEffect
    {
        std::shared_ptr<const EffectStatic> effect;
        int nextMoment = 0; ///< Server_Game::effectsNextMoment then
    };
    std::vector<EndedEffect> endedEffects;
    /// #3541: cards that effects dropped because of this resolve while they went on without them, in the order they
    /// were dropped; undo puts each back into its effect, if that still runs.
    QList<DroppedObject> droppedObjects;
    QList<ResolvedLimitUse> resolvedLimitUses; ///< ResolvedLimit$ counts this resolve added, taken back by undo
    /// DamageDone trigger offers (player id, card id of the stack token) this deal or resolve made; undo removes
    /// the ones still on a stack.
    QList<QPair<int, int>> offeredTokens;
    /// The this-turn history (rules/turn_history.h) as it was before the command that made this record, and the turn
    /// it belongs to; undo puts it back when that turn is still the current one.
    std::shared_ptr<const rules::TurnHistory> turnHistoryBefore;
    int turnHistoryEpoch = -1;

    /// The name to show this record to a viewer who may (@p maySeeHiddenName) or may not see a face-down spell's
    /// face: the real name only for its controller and a judge (CR 708.6), the public placeholder for everyone else.
    [[nodiscard]] QString displayName(bool maySeeHiddenName) const
    {
        return spellNameHidden && !maySeeHiddenName ? QStringLiteral("a face-down spell") : spellName;
    }
};

/**
 * Runs a spell's Forge script on the server (docs/forge-rules.md, build order steps 3 and 5), and
 * can undo a recorded resolve as a single atomic unit. An offered trigger (build order step 7) is resolved
 * the same way, from the Execute$ chain of the trigger it stands for.
 *
 * Supported today: spells with exactly one spell ability whose chain uses only Draw, GainLife,
 * LoseLife, Mill (fixed count), (BecomeMonarch and TakeInitiative run through the Venture handler family), Tap and
 * Untap of the one targeted permanent, DestroyAll, Destroy, ChangeZone (battlefield to graveyard, exile, hand or
 * library), Counter (a spell on any stack), DealDamage to a player and Cleanup, with no choices. At most one link may
 * have a target, which comes from the one arrow the caster drew from the spell. Everything is checked before anything
 * changes, so a refused resolve (or refused undo) leaves the game as it was. Effects run through the ordinary
 * primitives (draw, set counter, move card), so clients see normal events.
 */
class CardEffectResolver
{
public:
    CardEffectResolver(Server_Game *game, Server_Player *caster, const rules::CardScriptLibrary &library);

    /// Resolves @p card, which is on the caster's stack. Returns an empty string on success, or
    /// the reason nothing happened. When @p recordOut is provided and resolve succeeds, it is
    /// populated with everything needed to undo the resolve. When only part of the spell's effect
    /// chain is automated, supported links still resolve and @p warningOut receives a human-readable
    /// summary of the unautomated parts to finish by hand.
    /// A non-empty @p faceName that names one of the card's faces overrides the face the card is showing.
    ///
    /// Planning (everything up to the first board change) and execution are separate phases. With
    /// a @p cursor, a choice that has no stored answer stops planning: resolve returns an empty
    /// string with cursor->needed.valid set, and nothing has changed. Without a cursor such a
    /// resolve is refused.
    QString resolve(Server_Card *card,
                    Server_CardZone *stack,
                    GameEventStorage &ges,
                    ResolveRecord *recordOut = nullptr,
                    QString *warningOut = nullptr,
                    PromptCursor *cursor = nullptr,
                    const QString &faceName = {});

    /// resolve() without the GAP-LOG bookkeeping; call resolve().
    QString resolveImpl(Server_Card *card,
                        Server_CardZone *stack,
                        GameEventStorage &ges,
                        ResolveRecord *recordOut,
                        QString *warningOut,
                        PromptCursor *cursor,
                        const QString &faceName);

    /// Fills @p out with the battlefield cards and players (for a counterspell, the stack cards, zone "stack") the
    /// spell @p spell (on the caster's stack or in their hand) could legally target, using the same checks as
    /// resolve(). Changes nothing.
    void validTargets(const Server_Card *spell, Response_ValidTargets &out) const;

    /// Checks every precondition of undo() without changing anything; empty when undo would go ahead.
    static QString checkUndo(Server_Game *game, const ResolveRecord &record);
    /// Undoes @p record as a single unit. Checks all preconditions before mutating anything;
    /// returns an empty string on success, or the reason nothing happened.
    static QString undo(Server_Game *game, const ResolveRecord &record, GameEventStorage &ges);

    /// The two halves of undoing one ResolveUndoStep::Counter step: the precondition check (empty when fine)
    /// and the inverse change. Shared with combat damage undo.
    static QString checkCounterStep(Server_Game *game, const ResolveUndoStep &step);
    static void undoCounterStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

private:
    /// Resolve on a permanent spell: puts it onto the battlefield and records the move for undo.
    QString resolvePermanentSpell(Server_Card *card,
                                  Server_CardZone *stack,
                                  GameEventStorage &ges,
                                  ResolveRecord *recordOut,
                                  QString *warningOut);

    Server_Game *game;
    Server_Player *caster;
    const rules::CardScriptLibrary &library;
};

class Server_AbstractPlayer;

/// FIZZLE-SINGLE-TARGET: whether pointing the arrow @p startCard -> @p target would be a legal target for the spell or
/// ability on the stack, read from its script, as of now (the arrow is being drawn). Unknown for anything the server
/// can't read here (triggers, modal spells, split cards, unsupported links).
/// KW-BESTOW: paying the bestow cost (or undoing it) changes what the spell is: judge its arrows again.
void rejudgeArrows(Server_Game *game, Server_Player *caster, Server_Card *spell);

Server_Arrow::DrawnLegality arrowLegalityAtDraw(Server_Game *game,
                                                Server_AbstractPlayer *startPlayer,
                                                Server_Card *startCard,
                                                Server_ArrowTarget *target,
                                                quint64 *legalLinksOut = nullptr);

/// The arrows starting at @p card, as undo snapshots (a move of the card deletes them). Appends to @p out; an arrow
/// whose target can't be told is left out.
void snapshotArrowsOf(Server_Game *game, const Server_Card *card, QList<ResolveArrowSnapshot> &out);

namespace undoslots
{
/// The slot of every permanent on every battlefield.
QList<ResolveTableSlot> capture(Server_Game *game);
/// Puts permanents that are still on the battlefield back on the slot they had in @p slots.
void restore(Server_Game *game, const QList<ResolveTableSlot> &tableSlots, GameEventStorage &ges);
} // namespace undoslots

/// Damage marked on creatures, shared by spells (CardEffectResolver) and combat damage (CombatResolver):
/// the lethal-damage pass and the undo of what it records (docs/forge-rules.md, "Damage").
namespace serverrules
{
/// The permanents whose memory is unknown once a player does the offered trigger or ability @p card by hand: the
/// source of the offer first, then those of the members merged into it. Empty when the offer's chain remembers nothing
/// that another ability reads; an entry is null when that permanent left the battlefield. With @p takenOff the offer
/// was moved off the stack without a refused resolve: for an optional trigger that is how its player says no (the
/// Decline button does it), so nothing was remembered and the answer is empty.
QList<QPointer<Server_Card>> memoryKeepersOf(Server_Game *game,
                                             const rules::CardScriptLibrary &library,
                                             const Server_Card *card,
                                             const QString &faceName = {},
                                             bool takenOff = false);

/// OPPONENT-RESOLVES: the one opponent of @p controller that the trigger offer @p offer on their stack is about, who
/// may resolve it as well as they can; -1 when there is none or the server can't tell. This is the only place that
/// decides it, for the resolve command and for what clients are told (StackEntry.resolver_player_id).
///
/// Only the top object of the whole stack has one: nobody but the controller resolves a trigger from under a response.
///
/// The player is read from the trigger's event (a `Triggered*` player word), never from the board or the card's name:
/// whoever decides something first (`OptionalDecider$`, or the first link's `UnlessPayer$` or `Chooser$`), else the
/// player the first link acts on (`DefinedPlayer$` / `Defined$`). Every one of those words must name that same player.
/// A chain that takes a target stays the controller's, because they have to choose it. So does a trigger the server
/// builds from something other than a printed or granted trigger line (Ward, Sagas, reflexive and delayed ones).
int opponentWhoMayResolve(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Player *controller,
                          Server_Card *offer);

/// The controller of the triggered ability @p offer stands for: the recorded ability controller when
/// `OptionalDecider$` let another player hold the offer token (CR 603.3a), otherwise @p fallback (the stack owner).
Server_Player *offerAbilityController(Server_Game *game, const Server_Card *offer, Server_Player *fallback);
} // namespace serverrules

namespace creaturedamage
{
/// A creature an automated action has just marked damage on (the damage is already on the card).
struct Damaged
{
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr; ///< whose battlefield it is on
    int dealt = 0;                       ///< damage this action marked
    bool deathtouch = false;             ///< some of it came from a source with deathtouch
};

/// The creature's toughness from its displayed P/T, else its script; false when unknown.
bool toughnessOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &toughness);

/// What lethalLeft() could read about a permanent.
enum class LethalLeftStatus
{
    Known,     ///< left is the damage still needed to be lethal (0 when it already has lethal damage)
    Unknown,   ///< its type or toughness could not be read; reason says why
    NotTracked ///< not a creature, planeswalker or battle (no lethal threshold this helper tracks)
};

/// The result of lethalLeft(): how much more damage is needed for lethal (CR 120.4a, 702.2c, 704.5g, 704.5i, 704.5v).
struct LethalLeft
{
    LethalLeftStatus status = LethalLeftStatus::NotTracked;
    int left = 0;   ///< damage still needed to be lethal (0 when lethal already)
    QString reason; ///< when Unknown: the refusal to show ("...; resolve it by hand")
};

/// The damage still needed to be lethal to @p card after @p damageAlready (default: the damage marked on it), with
/// @p toughnessDelta the toughness change planned earlier in this resolve. A creature needs its toughness left, or
/// one point from a source with @p deathtouchSource while it has taken no lethal damage yet; a planeswalker or
/// battle needs its loyalty or defense counters left. @p alreadyLethal is for a damage batch whose earlier hits
/// already dealt lethal damage (a deathtouch hit, say): every further point is excess. When @p facts are given and
/// know its P/T, their toughness is used instead of reading the live card (damage offers run after the victim may
/// have died and lost its counters).
LethalLeft lethalLeft(const rules::CardScriptLibrary &library,
                      const Server_Card *card,
                      bool deathtouchSource,
                      int damageAlready = -1,
                      int toughnessDelta = 0,
                      bool alreadyLethal = false,
                      const rules::CardFacts *facts = nullptr);

/// Ogre Enforcer: the creature is destroyed by lethal damage only when one source marked it. This decides whether
/// lethal damage destroys (asked only by lethalVerdict), never how much damage is lethal (lethalLeft).
bool needsSingleSourceLethal(const rules::CardScriptLibrary &library, const Server_Card *card);

/// What the lethal-damage decision says about one creature.
enum class LethalVerdict
{
    Survives,          ///< the damage is not lethal
    Lethal,            ///< the creature is destroyed by it
    SingleSourceShort, ///< a creature that needs one source's lethal damage got less than lethal from any one source
    SourceUnknown ///< as SingleSourceShort, but with damage marked earlier (source unknown) one source may reach it
};

/// Toughness changes a resolve has planned but not yet run, which the lethal check counts (the steps have run by the
/// time the damage is checked). @p ptDelta is the resolve's plannedPtDelta (gains only); @p counterLoss is the
/// +1/+1 counters the plan takes off.
struct PlannedToughness
{
    std::function<void(const Server_Card *, int &power, int &toughness, bool gainsOnly)> ptDelta;
    int counterLoss = 0;
};

/// The one lethal-damage decision of the resolver ladder, applyLethal and the combat preview. CR 120.6/704.5g: lethal
/// when @p damage (all marked, earlier damage included) reaches the toughness; CR 702.2b/c: any @p deathtouch damage
/// is lethal (even as -1/-1 counters). With @p planned the toughness first takes the planned changes; the toughness
/// used is returned in @p effectiveToughness when given. A creature that can't be destroyed by lethal damage unless
/// a single source marked it needs @p largestSingle (the most one source marked) to reach the toughness. Damage
/// marked before (@p priorDamage) has no recorded source and may be from the same one (double strike, or a toughness
/// that dropped since): when both together reach the toughness it is SourceUnknown, which the caller must leave to the
/// players with a notice. SingleSourceShort means that no single source can have marked enough.
LethalVerdict lethalVerdict(const rules::CardScriptLibrary &library,
                            const Server_Card *creature,
                            int damage,
                            int toughness,
                            int largestSingle,
                            bool deathtouch,
                            int priorDamage = 0,
                            const PlannedToughness *planned = nullptr,
                            int *effectiveToughness = nullptr);

/// The lethal-damage pass. Creatures whose marked damage reaches their toughness, or that took deathtouch
/// damage, go to their owners' graveyards as one LeaveBattlefield step appended to @p record; the others get a
/// Damage step each. Lethal creatures that can't be destroyed automatically (unknown toughness, indestructible,
/// a regeneration ability, a stolen card with attachments, a replacement on the move) stay and get a
/// LETHAL_DAMAGE notice from @p noticePlayerId. Returns the (controller id, card id) of the creatures that died.
QList<QPair<int, int>> applyLethal(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const QList<Damaged> &damaged,
                                   ResolveRecord &record,
                                   GameEventStorage &ges,
                                   int noticePlayerId);

/// A creature moveZeroToughness was asked to move, and what happened to it.
struct ZeroToughnessMove
{
    int controllerId = -1; ///< whose battlefield it was on
    int cardId = -1;       ///< its id there before the move
    QString name;
    bool moved = false;
    QString reason; ///< when not moved: why the server left it
};

/// Moves creatures with toughness 0 or less from their controllers' battlefields to their owners' graveyards
/// through the ordinary move path (so dies triggers are recorded for offerTriggers), as one LeaveBattlefield step
/// appended to @p record (a graveyard redirect sends it to the zone it names, with one notice from @p noticePlayerId).
/// A creature that can't be moved safely (owner gone, a replacement it can't apply on the move, attached to a card of
/// another owner) stays and says why. Indestructible and regeneration don't matter here.
QList<ZeroToughnessMove> moveZeroToughness(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const QList<QPair<Server_Player *, Server_Card *>> &creatures,
                                           ResolveRecord &record,
                                           GameEventStorage &ges,
                                           int noticePlayerId = -1);

/// Undo halves for a LeaveBattlefield step: the check (empty when fine) and the move back. The latter
/// returns the new id of every restored card, keyed by (controller id, card id before it left).
QString checkLeaveStep(Server_Game *game, const ResolveUndoStep &step);

/// The LeaveBattlefield step @p at of @p steps without the cards a later shuffle step of the same record mixed into
/// their library: undoing that shuffle first puts them back where the move left them, so checkLeaveStep must not look
/// for them there yet.
ResolveUndoStep withoutShuffledAway(const QList<ResolveUndoStep> &steps, int at);
QMap<QPair<int, int>, int> undoLeaveStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);
/// Takes a Damage step's damage back off the card; damage that is gone already is skipped.
void undoDamageStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);
} // namespace creaturedamage

/// D4 DURATION-DUTIES: the moments at which an EndStepDuty can come due.
enum class DutyMoment
{
    EndStep,     ///< the beginning of an end step
    TurnEnded,   ///< the turn ended without its end step (it was skipped): what the end step would have done
    EndOfCombat, ///< the beginning of the end of combat step (or the combat phase left without reaching it)
    Upkeep,      ///< the beginning of an upkeep step
};

/// A moment the game has come to at which duties are done or durations end (RulesState::passedMoments). What is kept to
/// be given back by an undo is checked against those that came since, by the rule for what stayed on the battlefield.
struct PassedMoment
{
    int id = 0;          ///< goes up by one each time and never comes again, not even after a rewind
    bool isDuty = false; ///< @ref kind is a DutyMoment, otherwise a serverrules::DurationMoment::Kind
    int kind = 0;
    int playerId = -1;      ///< whose turn or step it was
    int turn = -1;          ///< for a duration
    bool again = false;     ///< an end step right after another: what was made in that one is due now
    bool takenBack = false; ///< an undo took the game back to before it

    bool operator==(const PassedMoment &) const = default;
};

/// TOKEN-ATEOT: what is due at @p moment. Exiles, sacrifices or destroys the permanents the effects with `AtEOT$` made
/// due then (see EndStepDuty), wherever on the battlefields they are now. Called by Server_Game when automation is on.
void runEndStepDuties(Server_Game *game, GameEventStorage &ges, DutyMoment moment = DutyMoment::EndStep);

#endif
