// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_REGISTRY_H
#define COCKATRICE_RULES_EFFECT_REGISTRY_H

#include "card_script.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QReadWriteLock>
#include <QSet>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace rules
{

struct TriggerScope;
struct CheckContext;
struct CheckResult;

/**
 * The support side of one effect API (docs/forge-rules.md, "Effect handlers"). The resolve side lives in
 * the network library (game/effect_handler.h), which this library can't see, so a family supplies the two
 * halves from two files: a check here, and plan/execute/undo there, registered under the same API names.
 */
struct EffectCheck
{
    /// When set and false for a link, check doesn't cover it: linkParams judges the link and the resolver's own arm
    /// handles it. Lets a family take over only part of an API (RemoveCounter with a kind pick).
    std::function<bool(const ScriptAbility &ability)> coversLink;
    /// The parameters the generic readers understand for a link check doesn't cover (every link, when check is
    /// unset). checkAbilityLink() refuses any other parameter.
    std::optional<QSet<QString>> linkParams;
    /// Adds to @p out the reasons one link with this API can't be automated; adds nothing when it can. Replaces
    /// the built-in parameter and target checks for the API; checkLinkParams() covers the common parameters.
    std::function<void(const CheckContext &context, CheckResult &out)> check;
    /// The check judges the link with the offered trigger itself (context.scope), so checkAbilityLink() doesn't
    /// re-judge its reasons with that context.
    bool judgesScope = false;
    /// Running the link may change a player's hand or the battlefield, so a later Discard or Sacrifice pick
    /// in the same chain can't be asked up front (reported as `prompt:after-<api>`).
    bool changesHand = false;
    bool changesBoard = false;
    /// The `Defined$` forms the family's handler reads once the offered trigger or an earlier link supplies them.
    /// The family checks a link without that context, and checkAbilityLink re-judges its `defined:<Api>.<form>`
    /// reasons with it as they are collected; a form this refuses keeps its reason. Unset reads every form the
    /// shared resolver answers. A family that judges `Defined$` against its own handler's forms refuses the rest here.
    std::function<bool(const ScriptAbility &ability, const QString &form)> readsDefined;
    /// The family's `Defined$` names players only, so a card the trigger's record supplies (`TriggeredTarget` as the
    /// damaged permanent, not the damaged player) settles none of its reasons.
    bool definedNamesPlayers = false;
};

/**
 * Effect checks by API name, the one owner of each: an API with no entry is unsupported. The built-in entries are
 * registered when the registry is first used (see effect_registry.cpp), and a second built-in entry for an API is a
 * startup failure. Tests may add, replace and remove entries afterwards.
 *
 * Safe from several game threads: every call takes the registry's lock, and the pointer find() returns stays valid
 * for the life of the process, even after the API is removed or registered again (the old check is kept, not freed;
 * only tests replace checks, so the kept ones stay few).
 */
class EffectRegistry
{
public:
    static EffectRegistry &instance();

    /// Registers @p check for @p api, replacing any earlier registration. While the built-in entries are being
    /// registered a replacement is a startup failure (see addOwner).
    void add(const QString &api, EffectCheck check);
    /// Registers @p check as the only owner of @p api; an existing entry is fatal.
    void addOwner(const QString &api, EffectCheck check);
    void remove(const QString &api);
    /// The entry for @p api when a family of its own checks it (check is set), else null.
    [[nodiscard]] const EffectCheck *find(const QString &api) const;
    /// The entry for @p api, family or parameters only; null for an unsupported API.
    [[nodiscard]] const EffectCheck *entry(const QString &api) const;
    /// The APIs find() answers.
    [[nodiscard]] QStringList apis() const;
    /// Every API with an entry.
    [[nodiscard]] QStringList allApis() const;
    /// Bumped by every add() and remove(), so a cached support verdict can tell the checks it used have changed.
    [[nodiscard]] quint64 generation() const
    {
        return generationCount.load(std::memory_order_acquire);
    }

private:
    EffectRegistry();
    EffectRegistry(const EffectRegistry &) =
        delete; // a singleton (instance()); the atomic counter forbids copies anyway
    EffectRegistry &operator=(const EffectRegistry &) = delete;
    mutable QReadWriteLock lock;
    QHash<QString, std::shared_ptr<const EffectCheck>> checks;
    /// Checks removed or replaced, kept so a pointer find() handed out earlier never dangles.
    QList<std::shared_ptr<const EffectCheck>> retired;
    std::atomic<quint64> generationCount{0};
    bool registeringBuiltIns = false;
};

/// The parameter checks every built-in API gets: unknown parameters (`param:<api>.<key>`), non-numeric
/// amounts (`expr:`), unsupported Defined$/ValidTgts$/ValidCards$ values and target counts. @p allowed
/// lists the API's own parameters; Cost$, SubAbility$, Optional$ and OptionalDecider$ are always allowed.
QStringList checkLinkParams(const ScriptAbility &ability,
                            const QSet<QString> &allowed,
                            bool playerChosen,
                            const QMap<QString, QString> *svars = nullptr);

/// Why a trigger line (the value of an SVar a `Triggers$` list names, or a `T:` line) can't be offered and run on
/// @p face, whose `svars` hold its Execute$ chain. Empty when it can. Used by the Effect-with-triggers check (FX-S3).
QStringList checkTriggerLine(const CardFace &face,
                             const ScriptAbility &trigger,
                             bool remembers = false,
                             bool remembersPlayers = false);
/// P3b: the same check for a trigger an Effect hosts (a `Triggers$` SVar of a `DB$ Effect` line). A `Static$ True` line
/// whose chain asks nothing is accepted: the server runs it at the end of the causing command. @p remembers says the
/// Effect keeps cards its trigger and chain read as `Remembered`. @p delayed says a DelayedTrigger link makes it, so
/// its chain can read the trigger that made it (`Spawner>`).
QStringList checkEffectTriggerLine(const CardFace &face,
                                   const ScriptAbility &trigger,
                                   bool remembers = false,
                                   bool delayed = false);
/// P3b: whether an Effect-hosted `Static$ True` line is one the runner resolves (not a no-op, its chain supported and
/// asking nothing). The offer then lifts the static refusal and queues it.
bool effectStaticTriggerRuns(const CardFace &face, const ScriptAbility &trigger, bool remembers);
/// Why an ability line (an `AB$` / `SP$` / `DB$` SVar, with its SubAbility$ chain read from @p face's SVars) can't be
/// run as written, with no trigger or target context. Empty when it can (GRANTED-ABILITIES S1).
QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability);
/// The same, with a remembered set already in hand: @p remembers when the ability is hosted by something that keeps
/// cards (`DB$ Effect | RememberObjects$ Targeted | Abilities$ X`), so its `Defined$ Remembered` reads that set.
QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability, bool remembers);
/// The same, judged in the offered trigger's context: a sub-chain a family runs (Repeat's pass) reads the trigger's
/// objects as the main chain does.
QStringList checkAbilityChain(const CardFace &face, const ScriptAbility &ability, const TriggerScope &triggerScope);
/// Why a static line can't be run on @p face (the reasons `checkStatic` gives for an `S:` line).
QStringList checkStaticLine(const CardFace &face, const ScriptAbility &ability);
/// The reasons an untargeted `ChangeZone` out of the caster's own library (a search) can't be automated
/// (effects/library_search.cpp, SEARCH-S3). Empty when the server can resolve it.
QStringList checkChangeZoneFromLibrary(const ScriptAbility &ability,
                                       bool playerChosen,
                                       const QMap<QString, QString> *svars = nullptr);

/// ZONE-MOVE-OPTIONS: why the `WithCountersType$` / `WithCountersAmount$` of a zone move can't be automated
/// (effects/zone.cpp). @p origins are the origins the shape grants counters from, @p destination the single
/// destination it grants them on, and @p api the effect the reason is reported under (ChangeZone by default;
/// ChangeZoneAll shares this reader). Empty when the link has neither parameter or the shape is one the server runs.
QStringList counterShapeReasons(const ScriptAbility &ability,
                                const QSet<QString> &origins,
                                const QString &destination,
                                const QMap<QString, QString> *svars = nullptr,
                                const QString &api = QStringLiteral("ChangeZone"));

/// The reasons the `ChangeNum$` of a hidden-zone ChangeZone can't be read (ZONE-S3): an integer of at least 1, or an X
/// / `Count$` amount the server works out when the effect resolves (needs the face's @p svars). Empty when it can.
QStringList checkChangeNum(const ScriptAbility &ability, const QMap<QString, QString> *svars);

/// T8-131: why the `DestAltSVar$` / `DestAltSVarCompare$` of a zone move can't be read: the alternative destination is
/// missing or the same, the compare isn't a plain literal test, or the expression isn't a supported count expression
/// (needs the face's @p svars). Empty when neither parameter is given or the shape is one the server runs.
QStringList destAltSVarReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars);

/// E1: `RemoveCounter | ValidTgts$ Player` with a player counter kind (or `CounterType$ All`): the counters come off
/// the targeted player. The support check (effects/counter_pick.cpp) and the resolve handler both read this.
bool removesPlayerCounters(const ScriptAbility &ability);

/// CULTIST-REMOVE-ALL: `RemoveCounter | ValidTgts$ Permanent,Opponent | TargetMin$ 0 | TargetMax$ 1 | Defined$ Targeted
/// | CounterType$ All | CounterNum$ All | RememberAmount$ True`: every counter comes off the one chosen permanent or
/// opponent (nothing when none is chosen) and the total taken is remembered (`Count$RememberedNumber`).
bool removesAllFromPermanentOrOpponent(const ScriptAbility &ability);

/// ASSIMILATE (effects/assimilate.cpp): the graveyard-to-battlefield `ChangeZone` an `Assimilate` link stands for, and
/// @p svars plus the SVar that move's `StaticEffect$` names (the Borg artifact type change). Both sides use them.
ScriptAbility assimilateAsChangeZone(const ScriptAbility &link);
QMap<QString, QString> assimilateSvars(const QMap<QString, QString> *svars);

/// `valid:` reasons for the ChangeType$ selector of @p ability. `cmcLEX` style numeric tests against X are allowed
/// when the face's X SVar is an amount the server can work out at resolve (effectsupport::evalAmount).
QStringList checkChangeType(const ScriptAbility &ability, const QMap<QString, QString> *svars);

/// The selectors of a library search's `ChangeType$ EACH A & B` ("search for an A card and a B card"). Empty when the
/// text isn't that shape; a part left blank comes back as an empty string.
QStringList eachChangeTypes(const QString &changeType);

/// The `Attacking$` value of a Dig or ChangeZone that enters the creature attacking the trigger's defending player or
/// a planeswalker they control. Rules, support check and server read this one literal.
QString attackingDefenderOrPlaneswalkerForm();

/// GRAVE-EACH: `ChangeType$ EACH A & B` picked from the caster's graveyard (or graveyard and exile): one question per
/// type, up to one card each. Taking none is the "you may", so `Optional$ True` asks nothing of its own.
bool picksOneOfEachFromGraveyard(const ScriptAbility &ability);
/// t8-1045: an untargeted `Hidden$ True` Exile-to-Battlefield ChangeZone whose every `ChangeType$` alternative names
/// `IsRemembered` (Rona, Tolarian Obliterator): the pick is bounded by the remembered cards. The support check and the
/// server's planChosen both read this one helper.
bool rememberedGainControlPick(const ScriptAbility &ability);
/// Whose graveyards an untargeted `ChangeZone` pick reads: true when it names no player ("exile a card from a
/// graveyard"), so every graveyard is offered and `ChangeType$` narrows it; false when the cards are the picker's own.
/// They are the picker's own when a player or a set of cards is named (`DefinedPlayer$`, `ValidTgts$`, `Defined$`,
/// `ChooseFromDefined$`), when the origins include a hidden zone ("your hand or graveyard"), when every type says so
/// (`YouOwn`, `YouCtrl`, or equal to the greatest value among your own graveyard's cards), and when there is no
/// `ChangeType$` at all, unless `GainControl$` is there, which only another player's card needs. @p svars are the
/// face's SVars. The server's planChosen reads its pool with this.
bool picksFromEveryGraveyard(const ScriptAbility &ability, const QMap<QString, QString> *svars);
/// M374: an `Optional$ True` Scry/Surveil that names other players (`Defined$ Player`, `Opponent`): each of them is
/// asked their own "may" by the handler, not the caster by the generic prompt.
bool scryAsksEachPlayer(const ScriptAbility &ability);
/// #2725: a Dig that exiles every card it looks at ("all but the bottom N"). Nothing is offered for a choice, so the
/// cap on looked cards does not apply to it.
bool digExilesEveryLookedCard(const ScriptAbility &ability);
/// T8-371: a `DB$ DealDamage | Defined$ Targeted | OptionalDecider$ TargetedController` (or ParentTargetedController):
/// the targeted permanent's controller answers the "may", not the caster.
bool dealDamageTargetControllerDecider(const ScriptAbility &ability);

/// `Reorder$ True` on a pick or search that puts cards on the top or bottom of a library: the chooser orders them.
/// Empty when the link has no Reorder$ or has that shape.
QStringList reorderReasons(const ScriptAbility &ability);

/// RAMP-SEARCH: the reasons a `ChangeZone` of `Defined$ Remembered` out of the caster's library can't be automated
/// (effects/library_search.cpp). Empty when the server can resolve it.
QStringList checkChangeZoneRememberedFromLibrary(const ScriptAbility &ability, bool playerChosen);

/// Whether @p ability is a gated (`ConditionPresent$` or `ConditionCheckSVar$`) move of `Defined$ Remembered` cards out
/// of the library. Its `Optional$ True` is asked by the handler, once the condition holds and there is a card to move.
bool movesRememberedFromLibraryIf(const ScriptAbility &ability);
/// T8-778: "put them on the bottom of your library in a random order": `Destination$ Library | LibraryPosition$ -1 |
/// RandomOrder$ True`, the one library-to-library move of named cards the server reads.
bool isRandomLibraryBottom(const ScriptAbility &ability);
/// A "you may" move of the remembered exiled card (Primal Surge). Its handler asks once an earlier step has shown it.
bool asksRememberedExileMove(const ScriptAbility &ability);
/// t8-1039: a "you may" move of the card an earlier link of the resolve imprinted out of exile (`Defined$ Imprinted |
/// Origin$ Exile | Optional$ True`, Tainted Pact's "you may put that card into your hand"). Its handler asks once the
/// earlier steps have shown the card, and its gate is read on the board they left.
bool asksImprintedExileMove(const ScriptAbility &ability);
/// Either of the moves above: the resolver pauses before it, so its question names a card that is shown.
inline bool asksExiledCardMove(const ScriptAbility &ability)
{
    return asksRememberedExileMove(ability) || asksImprintedExileMove(ability);
}

/// Built-in families, one file each under effects/. Called once by EffectRegistry's constructor.
void registerTapUntapChecks(EffectRegistry &registry);
void registerTapUntapAllChecks(EffectRegistry &registry);
void registerPhasesChecks(EffectRegistry &registry);
void registerExtraTurnChecks(EffectRegistry &registry);
void registerProliferateChecks(EffectRegistry &registry);
void registerDiceChecks(EffectRegistry &registry);
void registerAmassChecks(EffectRegistry &registry);
void registerAssimilateChecks(EffectRegistry &registry);
void registerManifestChecks(EffectRegistry &registry);
void registerTimeTravelChecks(EffectRegistry &registry);
void registerProtectionChecks(EffectRegistry &registry);
void registerAttachChecks(EffectRegistry &registry);
void registerChooseChecks(EffectRegistry &registry);
void registerExploreChecks(EffectRegistry &registry);
void registerLibraryLookChecks(EffectRegistry &registry);
void registerDigUntilChecks(EffectRegistry &registry);
void registerDiscoverChecks(EffectRegistry &registry);
void registerCascadeChecks(EffectRegistry &registry);
void registerRippleChecks(EffectRegistry &registry);
void registerSetStateChecks(EffectRegistry &registry);
void registerZoneChecks(EffectRegistry &registry);
void registerAirbendChecks(EffectRegistry &registry);
void registerZoneAllChecks(EffectRegistry &registry);
void registerBalanceChecks(EffectRegistry &registry);
void registerFixedTokensChecks(EffectRegistry &registry);
void registerGainControlChecks(EffectRegistry &registry);
void registerFightChecks(EffectRegistry &registry);
void registerTargetOnlyChecks(EffectRegistry &registry);
void registerEffectStaticChecks(EffectRegistry &registry);
void registerRegenerateChecks(EffectRegistry &registry);
void registerPreventDamageChecks(EffectRegistry &registry);
void registerAnimateChecks(EffectRegistry &registry);
void registerCounterDefinedChecks(EffectRegistry &registry);
void registerMultiplyCounterChecks(EffectRegistry &registry);
void registerCounterPickChecks(EffectRegistry &registry);
void registerCopyPermanentChecks(EffectRegistry &registry);
void registerCopySpellChecks(EffectRegistry &registry);
void registerChangeTargetsChecks(EffectRegistry &registry);
void registerChangeTextChecks(EffectRegistry &registry);
void registerExchangeTextBoxChecks(EffectRegistry &registry);
void registerDelayedTriggerChecks(EffectRegistry &registry);
void registerManaChecks(EffectRegistry &registry);
void registerImmediateTriggerChecks(EffectRegistry &registry);
/// What a reflexive trigger's `Execute$` chain (and every SVar it names) reads beyond its own links: the objects
/// `RememberObjects$` would carry (`Remembered`, `TriggerRemembered$...`, `DelayTriggerRemembered...` and kin; a
/// `Cleanup` link only forgets), and the trigger's own event amount (`TriggerCount$`). One predicate for the three
/// readers: checkImmediateTrigger judges `RememberObjects$` against the detailed flags, the enter batch's follow-up
/// gate (replacement_spec.cpp) refuses `carried` or `triggerCount` when the trigger carries nothing, and the resolve
/// handler (immediate_trigger_handler.cpp) refuses a missing carried record only when `carried` is set.
struct ImmediateExecuteReads
{
    bool carried = false;      ///< reads the carried objects, in any form
    bool triggerCount = false; ///< reads `TriggerCount$` (the amount the trigger's own event carries)
    bool cards = false;       ///< reads the carried cards (plain `Remembered` on a card API, `TriggerRemembered$Card*`)
    bool players = false;     ///< reads the carried players (`Defined$ Remembered` on a player API)
    bool cmc = false;         ///< reads `TriggerRemembered$CardManaCost`
    bool unsupported = false; ///< reads a carried-object form the offer does not supply (CardCounters and kin)
    bool delayTrigger = false; ///< reads `DelayTriggerRemembered` / `DelayTriggerRememberedLKI`, the delayed name
    bool unknown = false;      ///< a strict read named an SVar the face lacks or that does not parse
};
/// @p carriedPlayers says whether `RememberObjects$` puts players into the reflexive trigger, so a
/// `DelayTriggerRemembered` read is judged as a player read; the enter gate and resolve handler pass false.
/// @p strictUnknown also counts an SVar the chain names but @p svars lacks (or that does not parse) in `unknown`.
ImmediateExecuteReads immediateExecuteReads(const QString &execute,
                                            const QMap<QString, QString> &svars,
                                            bool carriedPlayers = false,
                                            bool strictUnknown = false);
/// True when the Execute$ chain @p execute (or any SVar it names) reads what the resolve remembered. An unknown SVar,
/// a missing @p svars map or an unreadable chain counts as reading it, so a guarded step never binds an opaque chain.
bool immediateExecuteReadsRemembered(const QString &execute, const QMap<QString, QString> *svars);

/// The context an ImmediateTrigger link of a replacement body (or a guarded step) is read in. The contexts differ only
/// in what they seed as Remembered, which amounts exist and whether a number can be carried into the reflexive trigger.
struct ImmediateTriggerContext
{
    enum class Remembered
    {
        None,        ///< no remembered card is seeded; Remembered comes from an earlier link or the source's memory
        SeededCard,  ///< one card is seeded as Remembered: the moved, entering or damaged card
        GuardedStep, ///< the cards a guarded step remembers, known only once that step ran
    };
    Remembered remembered = Remembered::None;
    bool replacedDamage = false;             ///< `ReplaceCount$DamageAmount` names the damage this body replaces
    bool carriesNumber = true;               ///< `TriggerAmount$` / `RememberSVarAmount$` may carry a number
    bool remembersEach = true;               ///< `RememberEach$` may offer one trigger per remembered object
    bool carriesDiscarded = true;            ///< `RememberDiscarded$` may carry discarded cards
    bool announces = true;                   ///< `Announce$` / `AnnounceMax$` may name an announced cost count
    bool onlySeededRememberObjects = false;  ///< `RememberObjects$` may only name the seeded remembered card
    bool executeNeedsCarriedObjects = false; ///< an Execute$ read of Remembered needs RememberObjects$ to carry it
    bool guardedGate = false;                ///< bind only the `ConditionDefined$ Remembered` card gate
};

/// The contexts of the readers: an ordinary trigger (the default context), a Moved body follow-up, an entering
/// body's follow-up, a DamageDone chain link, and the gate after a guarded remembering step.
inline ImmediateTriggerContext immediateTriggerDefaultContext()
{
    return {};
}
inline ImmediateTriggerContext immediateTriggerMovedContext()
{
    ImmediateTriggerContext context;
    context.remembered = ImmediateTriggerContext::Remembered::SeededCard;
    context.announces = false; // a replacement body's follow-up has no ability cost whose count is announced
    return context;
}
inline ImmediateTriggerContext immediateTriggerEnterContext()
{
    ImmediateTriggerContext context;
    context.remembered = ImmediateTriggerContext::Remembered::SeededCard;
    context.carriesNumber = false;
    context.remembersEach = false;
    context.carriesDiscarded = false;
    context.announces = false;
    context.onlySeededRememberObjects = true;
    context.executeNeedsCarriedObjects = true;
    return context;
}
inline ImmediateTriggerContext immediateTriggerDamageContext()
{
    ImmediateTriggerContext context;
    context.remembered = ImmediateTriggerContext::Remembered::SeededCard;
    context.replacedDamage = true;
    context.announces = false;
    return context;
}
inline ImmediateTriggerContext immediateTriggerGuardedContext()
{
    ImmediateTriggerContext context;
    context.remembered = ImmediateTriggerContext::Remembered::GuardedStep;
    context.carriesNumber = false;
    context.remembersEach = false;
    context.carriesDiscarded = false;
    context.announces = false;
    context.guardedGate = true;
    return context;
}

/// What the shared ImmediateTrigger check found. @ref reasons is every reason the link cannot be read;
/// @ref contextReasons is the subset the context itself refuses (a key the context has nothing to supply for), so the
/// enter gate can name its own refusal before the link's other reasons.
struct ImmediateTriggerCheck
{
    QStringList reasons;
    QStringList contextReasons;
};

/// The one check of whether an ImmediateTrigger link may be read in @p context. registerImmediateTriggerChecks uses
/// the default context; replacement-body Moved, enter and DamageDone paths and the guarded-step gate pass their own.
ImmediateTriggerCheck checkImmediateTriggerInContext(const ScriptAbility &ability,
                                                     bool playerChosen,
                                                     const QMap<QString, QString> *svars,
                                                     const ImmediateTriggerContext &context);
void registerAttackExertChecks(EffectRegistry &registry);
void registerAttackEnlistChecks(EffectRegistry &registry);
void registerPeekAndRevealChecks(EffectRegistry &registry);
void registerRearrangeTopChecks(EffectRegistry &registry);
void registerPlayChecks(EffectRegistry &registry);
/// REMEMBERED-PLAY: one Play `ValidSA$` alternative as a card selector (`Spell.cmcLE4` -> `Card.nonLand+cmcLE4`);
/// empty when its base is not a spell kind. Shared by the support check and the server's Play handler.
QString playSASelector(const QString &part);
void registerRepeatEachChecks(EffectRegistry &registry);
void registerBranchChecks(EffectRegistry &registry);
void registerShuffleChecks(EffectRegistry &registry);
void registerDiscardUnlessChecks(EffectRegistry &registry);
void registerLifeEndChecks(EffectRegistry &registry);
void registerVentureChecks(EffectRegistry &registry);
void registerDayTimeChecks(EffectRegistry &registry);
void registerVoteDoneChecks(EffectRegistry &registry);
void registerRestartGameChecks(EffectRegistry &registry);

} // namespace rules

#endif
