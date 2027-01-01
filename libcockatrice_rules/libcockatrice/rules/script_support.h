// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SCRIPT_SUPPORT_H
#define COCKATRICE_RULES_SCRIPT_SUPPORT_H

#include "card_script.h"
#include "trigger_spec.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * Decides what the server may automate on a card face (see docs/forge-rules.md, "Coverage").
 *
 * An ability (`A:` or `T:` line) is automated when everything its SubAbility$/Execute$ chain
 * uses is supported. The whole face stays manual when any `S:` or `R:` line is unsupported,
 * because those change the game continuously. Reasons are short `category:detail` strings that
 * the coverage tool counts, e.g. `api:Tap`, `param:DealDamage.DividedAsYouChoose`.
 */
struct AbilitySupport
{
    QString source; ///< `A:0`, `T:1`: line kind and index on the face.
    QString api;
    bool supported = false;
    QStringList reasons;
    /// Support-only reasons (`pump-kw-manual:<family>`, `granted-kw-manual:<family>`) for keywords the link grants
    /// while their trigger, permission or cost stays with the players. They make the support badge partial but do
    /// not refuse the link. See FaceSupport.
    QStringList manualReasons;
};

/**
 * One `K:` line, reported on its own (KCOV). Informational: a keyword line never vetoes a face and never
 * changes which faces count as automated. `family` is the keyword name before the first `:`; `parsed` is true
 * when a spec parser (Enchant, Equip, alternative costs, etbCounter) understood the whole line; `reasons` says
 * why not (`keyword:Equip.cost`). Keywords no parser covers (`Flying`, `Chapter`, ...) are `parsed = false`
 * with no reasons and `recognised = false`.
 */
struct KeywordSupport
{
    QString source; ///< `K:0`: line kind and index on the face.
    QString family; ///< `Enchant`, `Cycling`, `Flying`, `Protection from black`, ...
    bool recognised = false;
    bool parsed = false;
    QStringList reasons;
};

struct FaceSupport
{
    /// True when any unsupported static or replacement is present on the face.
    bool vetoed = false;
    /// Scoped vetoes: true only when an unsupported static or replacement can affect that domain.
    bool etbVetoed = false;
    bool abilitiesVetoed = false;
    /// Which kind of line caused the veto (both can be set).
    bool vetoedByStatic = false;
    bool vetoedByReplacement = false;
    QStringList vetoReasons;
    /// Support-only reasons for a granted keyword whose trigger, permission or cost stays with the players. They do
    /// not veto the face (the grant still runs and `supported()` is unchanged): only the support badge reports them.
    QStringList manualReasons;
    QList<AbilitySupport> abilities;
    /// `K:` lines in order. Reporting only; see KeywordSupport.
    QList<KeywordSupport> keywordLines;

    /// The face can be automated at all and at least one of its abilities, statics or replacement lines runs.
    [[nodiscard]] bool anythingAutomated(const CardFace &face) const;
    /// True when enters-the-battlefield replacements/keywords on this face are automated and not ETB-vetoed.
    [[nodiscard]] bool hasAutomatedEtb(const CardFace &face) const;
};

FaceSupport checkSupport(const CardFace &face);

/// Whether @p face carries a CantAttack static reading the direction its permanent chose
/// (`DefenderNotNearestToYouInChosenDirection$ True`).
bool hasChosenDirectionStatic(const CardFace &face);

/// Whether @p face is marked `SVar:NonStackingEffect:True`: a new copy of its effect replaces the older one
/// (Mystic Barrier's "last chosen direction"), unlike a face that keeps its own (Pramikon).
bool isNonStackingEffect(const CardFace &face);

/// Whether @p trigger of @p face is an enters or battlefield Phase trigger that ends in a lone `DB$ ChooseDirection`
/// (Mystic Barrier): the permanent keeps the choice. Dies, leaves and other Modes are not.
bool triggerKeepsDirection(const CardFace &face, const ScriptAbility &trigger);

/// Whether the trigger at @p triggerIndex of @p face (the index an offered trigger carries) keeps its closing
/// direction choice for the face's own CantAttack `DefenderNotNearestToYouInChosenDirection` static. Decided per
/// trigger, so the support check and the server's runtime agree: a face's other trigger ending in a lone
/// `DB$ ChooseDirection` that is not kept (dies, leaves) stays refused even when the face has the static.
bool offeredTriggerKeepsDirection(const CardFace &face, int triggerIndex);

/// Trigger-event values available inside a trigger's Execute$ chain (and never on SP$/AB$ lines).
/// TRIG-CTX: the rules-side mirror of the server's TriggerEventRecord (server_card.h): each flag says the trigger mode
/// fills the record field a Triggered* name reads (player, card controller/owner, card, activator, amount).
struct TriggerScope
{
    bool hasTriggeredPlayer = false;         ///< Defined$ TriggeredPlayer
    bool hasTriggeredCardController = false; ///< Defined$ TriggeredCardController
    bool hasTriggeredCardOwner = false;      ///< Defined$ TriggeredCardOwner
    bool hasTriggeredCard =
        false; ///< Defined$ TriggeredCard / TriggeredCardLKICopy: the permanent that entered, still on a battlefield
    bool hasTriggeredNewCard =
        false; ///< Defined$ TriggeredNewCard(LKICopy): the event card in the zone it moved to (LKI-TRIGGERED)
    /// P3d1: the event card now sits in a graveyard (a dies trigger, or a zone change to a graveyard): a trigger's own
    /// `Cost$ ExileAnyGrave<1/Card.TriggeredNewCard>` can exile it.
    bool newCardInGraveyard = false;
    bool hasTriggeredAttacker = false; ///< Defined$ TriggeredAttacker(LKICopy): the attacking creature (LKI-TRIGGERED)
    bool hasTriggeredBlocker = false;  ///< the record names the one blocking creature and its controller
    bool hasTriggeredSource = false;   ///< Defined$ TriggeredSource(LKICopy): the one object that dealt the damage
    bool hasTriggeredDefendingPlayer = false;    ///< Defined$ TriggeredDefendingPlayer: the attacked player
    bool hasTriggeredAttackerController = false; ///< Defined$ TriggeredAttackerController: the attacker's controller
    bool hasTriggeredTargetCard = false;         ///< Defined$ TriggeredTarget(LKICopy) as a card: the permanent damaged
    bool hasTriggeredSourceController = false;   ///< Defined$ TriggeredSourceController: who controlled the source
    bool hasTriggeredTarget = false;             ///< Defined$ TriggeredTarget: the player damaged
    bool hasTriggeredActivator = false;          ///< UnlessPayer$ TriggeredActivator: the player who cast the spell
    bool hasTriggeredSpell = false;              ///< TriggeredSpellAbility$CardManaCostLKI: the trigger is a SpellCast
    /// STACK-OBJECTS: Defined$ TriggeredSourceSA: the trigger's event has a source spell ability (a spell cast, a
    /// copied spell, a targeting spell or ability, an activated ability).
    bool hasTriggeredSourceSA = false;
    /// Defined$ TriggeredCauseController: the event recorded the controller of the spell or ability that caused it
    /// (a discard).
    bool hasTriggeredCauseController = false;
    bool hasTriggeredAbilityCard = false; ///< TriggeredSpellAbility$CardManaCost: the Saga of a final chapter
    bool hasTriggeredCardFacts =
        false; ///< TriggeredCard$CardPower and kin: the event card's last-known facts (kept after it leaves)
    bool hasLifeAmount = false;    ///< TriggerCount$LifeAmount
    bool hasDamageAmount = false;  ///< TriggerCount$DamageAmount
    bool hasTriggerAmount = false; ///< TriggerCount$Amount
    /// TriggeredCounterMap$: the trigger is a card-counter CounterAddedOnce one, whose record names the kind put on
    bool hasCounterMap = false;
    bool hasRollResult = false;    ///< TriggerCount$Result: the trigger is a RolledDie one (one die)
    bool hasRollHighest = false;   ///< TriggerCountMax$Result: the trigger is a RolledDieOnce one
    bool hasScryNum = false;       ///< TriggerCount$ScryNum: the trigger is a Scry one
    bool hasScryBottom = false;    ///< TriggerCount$ScryBottom: the trigger is a Scry one
    bool hasStormCount = false;    ///< TriggerCount$CurrentStormCount: the trigger is a SpellCast
    bool hasAttackerCount = false; ///< TriggerObjectsAttackers$Amount: the trigger is an AttackersDeclared one
    /// Defined$ TriggeredOpponentVotedSame / Diff and TriggeredPlayersOpponentVotedDiff$Amount: a Vote trigger
    bool hasVoteLists = false;
    bool hasOpponentsAttackedCount =
        false; ///< PlayerCountPropertyYou$OpponentsAttackedThisCombat: the trigger is an AttackersDeclared one
    /// An offered trigger of a face with a CantAttack `DefenderNotNearestToYouInChosenDirection` static: a closing
    /// `DB$ ChooseDirection` is kept on the source permanent for that static (Mystic Barrier).
    bool keepsDirection = false;
    /// an AttackersDeclared trigger's own AttackedTarget$ `life<op><SVar>` properties (as written)
    QStringList attackedLifeProps;
    bool hasGift = false; ///< the face has `K:Gift`: `Promised`, Count$PromisedGift and the gift gate are readable
    bool triggeredCardDied = false; ///< Dies or Sacrificed: the triggering card is in the graveyard by then
    bool hasTriggeredCards =
        false; ///< Defined$ TriggeredCards: the ChangesZoneAll batch's cards that matched this trigger's ValidCards$
    /// LKI-TRIGGERED plural spellings: the event keeps the whole list, not the one object, so each has its own flag.
    bool hasTriggeredAttackers = false;   ///< Defined$ TriggeredAttackers: every attacker of a declaration
    bool hasTriggeredBlockers = false;    ///< Defined$ TriggeredBlockers: every blocker of a blocked attacker
    bool hasTriggeredSources = false;     ///< Defined$ TriggeredSources: every source of a damage batch
    bool hasTriggeredTargets = false;     ///< Defined$ TriggeredTargets: every thing a damage batch damaged
    bool hasTriggeredTappedCards = false; ///< Defined$ TriggeredSpellAbility>TappedCards: an AbilityCast event
    bool hasTriggeredSpellAbilityTargets =
        false; ///< Defined$ TriggeredSpellAbilityTargets: the triggering spell's targets
    /// LKI-TRIGGERED: whether `Defined$ TriggeredCard` is read from this event's record. The entry hands the
    /// permanent itself over; a leave trigger names the card in its new zone (defined_resolver reads the record's
    /// new card), which the event supplies with its last-known facts.
    [[nodiscard]] bool readsTriggeredCard() const
    {
        return hasTriggeredCard || (hasTriggeredNewCard && hasTriggeredCardFacts);
    }
    /// A delayed trigger carries a player (`RememberObjects$ RememberedController`): its chain reads it as
    /// `Remembered` for a player effect (Draw).
    bool hasRememberedPlayer = false;
    /// SPAWNER-REF: the chain belongs to a delayed or reflexive trigger, whose offer keeps the record of the trigger
    /// that made it: `Defined$ Spawner>Triggered...` has something to read.
    bool hasSpawner = false;
    bool replacementBody = false; ///< C1-5: a `ReplaceWith$ <DB$>` body is being checked: Defined$ ReplacedPlayer names
                                  ///< the replaced player
};

/// Which triggered players and counts @p trigger supplies to its Execute$ chain.
TriggerScope triggerScopeFor(const ScriptAbility &trigger);
/// The same for a parsed trigger event kind (the server fills the TriggerEventRecord fields this says exist).
TriggerScope triggerScopeFor(TriggerSpec::Event event);

class CountExpr;
/// TRIG-CTX-b: every trigger value @p expr reads is one the trigger's event fills (@p scope).
bool triggerValuesReadable(const CountExpr &expr, const TriggerScope &scope);

/// review-G6-L3: how the resolver plans a link's UnlessCost$ (the late markers are its own records, not params).
enum class LateUnless
{
    No,       // judged as written
    Late,     // t8-796a: asked when the plan reaches the link, the payer having picked the number it reads
    LateStore // t8-796c: the same, in a pass body the chain walk judged, so a store link may carry it
};

/// Checks one ability link in isolation (without following SubAbility$). Returns the unsupported
/// reasons for this link, or an empty list when the link can be automated.
/// @p svars (the face's SVars) lets amount parameters such as `NumDmg$ X` be judged as computed amounts; without
/// them only plain integers pass.
/// @p lateUnless: the resolver plans this link's UnlessCost$ late (when the plan reaches it); it is judged with the
/// payer as the picker of the number it reads.
QStringList checkAbilityLink(const ScriptAbility &ability,
                             bool playerChosen = false,
                             const QMap<QString, QString> *svars = nullptr,
                             const TriggerScope &triggerScope = {},
                             bool hasTarget = false,
                             LateUnless lateUnless = LateUnless::No);

/// SPLICE (CR 702.46c): one card spliced onto a spell, read as part of that spell's chain.
struct SplicedChain
{
    CardFace face;                ///< the host face with the spliced card's SVars merged in under their final names
    QList<ScriptAbility> links;   ///< the spliced card's `SP$` links, SVar references renamed to match face.svars
    QMap<QString, QString> added; ///< the SVars it adds to the spell, final name -> value
};

/// SPLICE: @p spliced's text merged into @p host. A name @p host or @p taken (the SVars of the cards spliced in
/// before it) already defines is renamed under @p prefix, and every reference to it in the card's own values and
/// links is renamed with it, so two cards' DBDraw never overwrite each other. The links keep the same chain check
/// as any other link (they are expanded into the host's chain like a Charm mode's).
SplicedChain
spliceChain(const CardFace &host, const CardFace &spliced, const QString &prefix, const QMap<QString, QString> &taken);

/// ZONE-MOVE-OPTIONS `MaxTotalTargetCMC$` / `MaxTotalTargetPower$` (@p key) on a targeted card move (ChangeZone,
/// Destroy): the targets' total value may not pass the limit. An integer, or an `X` / `Count$...` amount the server
/// works out when it plans the move (needs the face's @p svars). A limit reading a target or a trigger value, or one
/// that does not parse, stays manual. Empty when the key is absent or readable.
QStringList targetLimitReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars, const QString &key);

/// True for a parameter whose value is prompt/title text or an advisory marker: the resolver never reads it, so a
/// value that mentions Remembered/Imprinted there changes no rule.
bool isIgnoredParam(const QString &key);

/// The part of isIgnoredParam that is only prompt/title text, AI hints or card-header markers: no rule reads it.
bool isCosmeticOrAiParam(const QString &key);

/// Keys that say when, from where, by whom, how often or at what other cost an ability is used. An effect reader
/// skips them, but none may be dropped unless something enforces it.
bool isActivationRestrictionKey(const QString &key);

/// A `Static$ True` line on a permanent entering the battlefield whose chain is one `AB$ PutCounter` on itself paying a
/// Cost$ (an as-enters optional cost). The server offers it as an ordinary enters trigger instead of a static run.
bool staticEntersCostTrigger(const CardFace &face, const ScriptAbility &trigger);

/// A `Origin$ Battlefield | ValidCard$ Card.Self` line (with or without `Static$ True`) whose chain is only
/// `Cleanup | ClearImprinted$ True`: a permanent that leaves is a new object holding no imprints (Server_Card), so
/// there is nothing to run and the line must not reach the stack as an offer.
bool selfLeaveClearsImprintTrigger(const CardFace &face, const ScriptAbility &trigger);

/// AUX-PLAYER-TARGET: the link names its own cards with `Defined$` and names only players with `ValidTgts$`. The two
/// do not name two subjects: the handler acts on Defined$ and reads the player for a count or a cost
/// (`TargetedPlayer$...`, `UnlessPayer$ Targeted`, a chooser). The support check and the handlers share this so they
/// stay in step.
bool definedBesidePlayerTarget(const ScriptAbility &ability);

/// A Token link whose only use of its targets is to count what the targeted players control: `ValidTgts$` names
/// players alone, the tokens are the caster's, `TokenAmount$` is a `Count$Valid <X>.TargetedPlayerCtrl` SVar and no
/// later link reads the targets. Such a link takes any number of target players and counts over all of them.
bool tokenCountsTargetedPlayers(const ScriptAbility &ability, const QMap<QString, QString> &svars);

/// ACTING-PLAYER Chooser$: whether @p who names exactly one player who can answer a link's prompts. Every
/// player-valued key goes through PlayerSpec (one form read once, not per effect). `Opponent` is one player at a
/// table: the only opponent, or the one the caster picks (the server asks); `DefendingPlayer` is Forge's spelling of
/// TriggeredDefendingPlayer. A set of players (`Player`, `Opponents`, `Each`) or an unknown form cannot answer as one.
bool chooserNamesOnePlayer(const QString &who);

/// T5-TARGET-KEYS: `TargetValidTargeting$` narrows a link's target to a stack object whose own targets are named
/// here: comma-separated player words (`You`, `Player`, ...) or card selectors (`Permanent`), a trailing
/// `inRealZoneBattlefield` meaning the battlefield. @p reasonName is the key's own refusal for an empty filter; an
/// unreadable selector reports its own `valid:` reason. Shared by every API that reads the filter (Counter,
/// ChangeZone from the stack, CopySpellAbility).
QStringList targetValidTargetingReasons(const QString &targeting, const QString &reasonName);

/// ZONE-WORDS: one shared read of a static's zone parameter (@p key, usually `EffectZone`): a comma list of Forge
/// zone words, defaulting to Battlefield. Every word not in @p allowedZones appends `zone:<word>` to @p reasons and
/// makes the result false. `All` sets @p everyZone (when given) and is accepted; `Command` sets @p commandZone only
/// when it is allowed. Readers pass what they can actually run, so a zone is refused once, the same way everywhere.
bool staticZoneOk(const ScriptAbility &ability,
                  const QSet<QString> &allowedZones,
                  QStringList &reasons,
                  const QString &key = QStringLiteral("EffectZone"),
                  bool *everyZone = nullptr,
                  bool *commandZone = nullptr);

/// True for a Continuous static that adds, removes or sets types (AddType$, RemoveType$, SetType$,
/// RemoveCardTypes$, AddAllCreatureTypes$ and the like).
bool changesTypes(const ScriptAbility &ability);

/// PUMP-HIDDEN-KW: the normalised names `pumpKeywords` gives the three hidden keywords a Pump grants.
inline constexpr const char *kPumpCantBlock = "can't block";
/// `HIDDEN CARDNAME can't attack or block.` expands (in `pumpKeywords`) into `kPumpCantBlock` plus this.
inline constexpr const char *kPumpCantAttack = "can't attack";
inline constexpr const char *kPumpNoUntap = "doesn't untap during its controller's next untap step";
inline constexpr const char *kPumpSwitchPT = "power and toughness switched";
/// `HIDDEN CARDNAME must be blocked if able.` and `HIDDEN All creatures able to block CARDNAME do so.`: advisory
/// combat requirements on the attacker (server_combat_restrictions.cpp).
inline constexpr const char *kPumpMustBeBlocked = "must be blocked if able";
inline constexpr const char *kPumpAllMustBlock = "all creatures able to block it do so";
/// The normalised name of a `HIDDEN ...` Pump keyword the server models, or empty for any other keyword.
QString hiddenPumpKeyword(const QString &keyword);

/// The simple keywords of a Pump$/PumpAll$ `KW$` list (`Flying & Trample`), in order. Anything else
/// (protection, `Hexproof:Card.Red`, unknown words) is appended to @p unsupported when given.
QStringList pumpKeywords(const QString &kw, QStringList *unsupported = nullptr);

namespace detail
{
/// KW-COST-FORMS: whether a cost-bearing keyword (`Equip:0`, `Crew:2`, `Outlast:GW`, `Ward:Sac<1/Permanent>`, ...)
/// has a shape the cost readers understand. @p svars resolves `X` and a `ReduceCost$` amount.
bool grantedCostKeywordReadable(const QString &keyword, const QMap<QString, QString> &svars = {});

/// PUMP-COST-KW: the manual reason `pump-kw-manual:<family>` for a Pump/PumpAll `KW$` keyword whose rules the
/// server does not run from the granted copy in this ability's context, or empty when the keyword is read (a combat
/// keyword, a Pump Zone: Graveyard cast permission, a battlefield Equip, ...) or is not a cost-bearing keyword.
QString pumpKeywordManualReason(const ScriptAbility &ability, const QString &keyword);
} // namespace detail

/// GRANTED-KW-MANUAL: the family of a keyword a battlefield static or buff grants whose trigger, permission or cost
/// the server does not run from the granted copy (`Afterlife`, `Storm`, `Equip`, ...), or empty when the granted
/// copy is read. @p buffGrant is true for an Animate/Pump until-end-of-turn buff (which runs a granted Equip).
QString
grantedKeywordManualFamily(const QString &keyword, const QMap<QString, QString> &svars = {}, bool buffGrant = false);

namespace detail
{
/// ACTIVATION-GATES: the server phase numbers an `ActivationPhases$` list names (`Upkeep->BeginCombat`,
/// `Declare Attackers`, comma separated); empty when any name is unknown or a range runs backwards. Forge's Cleanup
/// follows the end step and the server has no phase of its own for it, so it shares the end-of-turn phase. The
/// activated-ability gate (ActivationRestriction::parse) and the mana path (ManaAbility::activationPhases) both
/// read through this one table.
QSet<int> activationPhaseNumbers(const QString &text);
} // namespace detail

/// PLAYER-PROTECTION: the keyword a player-subject Pump gives the player.
inline constexpr const char *kPlayerProtectionKeyword = "Protection from everything";
/// True for `DB$ Pump | Defined$ You | KW$ Protection from everything`: the caster gains protection from everything
/// for the duration (damage to the player is prevented). Any other player-subject pump stays manual.
bool isPlayerProtectionPump(const ScriptAbility &ability);

/// PLAYER-HEXPROOF-2: true for `Pump | Defined$ You (or Player) | KW$ Hexproof (and/or Shroud)`: the player(s) gain
/// that keyword for the duration. A separate helper, so protection (which also stops damage) is not widened.
bool isPlayerKeywordPump(const ScriptAbility &ability);

/// DR2c: the effects whose resolver reads `Defined$ Targeted` / `ParentTarget` as the player an earlier targeting link
/// of the chain chose (and `TargetedController` as the controller of the card it chose). The rules check and the
/// server resolver both read this one table, so a form is never supported on one side only.
const QSet<QString> &playerDefinedApis();
/// Every effect API the support check knows, built in or registered: what a guard test must cover (sorted).
QStringList effectApis();

/// COUNTERS-REMAIN: true for `Mode$ CountersRemain | ValidCard$ Card.Self | EffectZone$ All`, the card's own line that
/// keeps its counters when it moves to any zone but a hand or library. Any other form (another card, a gate, another
/// hosting zone) is not read; @p reasons (when given) gets why.
bool countersRemainStatic(const ScriptAbility &ability, QStringList *reasons = nullptr);

/// T8-848: a `Mode$ WitherDamage` static with nothing but its description: all damage is dealt as though its source had
/// wither. A line with a `ValidSource$`, a gate or any other key is not read, so it stays manual.
bool isWitherDamageStatic(const ScriptAbility &ability);

/// Parameter keys that never change what a card does (AI hints, display text).
bool isIgnoredParam(const QString &key);

/// `Flag$ True` on a script ability: @p key is a case-insensitive true flag.
bool isTrue(const ScriptAbility &ability, const char *key);

namespace detail
{
/// Whether @p ability carries only @p keys and ignored parameters.
bool onlyKeys(const ScriptAbility &ability, const QSet<QString> &keys);

/// RX1/D3: whether @p svarValue is exactly `DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile`,
/// the tail that exiles a once-only Effect itself.
bool isSelfExileTail(const QString &svarValue);

/// True when @p key is not a plain number but an amount the server works out when it resolves (`X`, `Count$...`)
/// that reads nothing the effect context lacks (a target or a trigger's amounts).
bool isComputedAmount(const ScriptAbility &ability, const QString &key, const QMap<QString, QString> *svars);
} // namespace detail

/// REBLAME: @p reason attributed to the API that emitted it. A bare `param:<key>` becomes `param:<api>.<key>`, and a
/// family prefix (`token-param:<key>`, ...) keeps its prefix with the API after it (`token-param:Token.<key>`). Reasons
/// that already name something after the prefix (a dot) and non-parameter reasons are returned unchanged, so a
/// parser can pass every reason it emits through this.
QString attributedParamReason(const QString &api, const QString &reason);

/// DR2h: a GenericChoice with `TempRemember$ Chooser` remembers the chooser for the picked branch. The branch's
/// `Defined$` / `UnlessPayer$` `Remembered` (or `Player.IsRemembered`) become that player (the RepeatEach player word,
/// with @p playerId when it is known; -1 for the support check). Nothing else in the branch changes.
/// `Player.IsRemembered` always names the chooser (the branch runs for it); a bare `Remembered` only does with
/// @p bareRemembered (`TempRemember$ Chooser`), since otherwise it may name cards an earlier link remembered.
ScriptAbility bindTempRememberedChooser(const ScriptAbility &branch, int playerId = -1, bool bareRemembered = true);

/// ACTIVATION-LIMIT: the generic timing params of an activated ability, read the same for every API.
/// `SorcerySpeed$ True` = own main phase with an empty stack; `ActivationLimit$ N` = at most N activations of this
/// ability of this card per turn; `Exhaust$ True` = once per object, ever; `PowerUp$ True` = once per object, ever,
/// plus a cost reduction by the card's own mana cost while it is summoning sick (entered the battlefield this turn).
/// `Boast$ True` = only if the source attacked this turn, and once each turn; `GameActivationLimit$ 1` = once per
/// object, ever (any other count is manual); `ActivationPhases$` = only in the named phases, and with
/// `ActivationFirstCombat$ True` not once an earlier combat this turn is over.
/// `reasons` is non-empty when a value cannot be read (the ability stays manual).
struct ActivationRestriction
{
    bool sorcerySpeed = false;
    int limit = 0; ///< 0 = no limit
    /// `ActivationLimit$` that is not a number but a count expression the server works out when the ability is
    /// activated (set only when parse() is given the face's SVars). Empty when the limit is a number or unread.
    QString limitText;
    bool exhaust = false;
    bool powerUp = false;
    bool blessing = false; ///< `Activation$ Blessing`: only while controller has the city's blessing
    bool boast = false;
    bool oncePerGame = false;
    QSet<int> phases; ///< server phase numbers (1 = upkeep .. 10 = end step) it may be activated in; empty = any
    bool firstCombat = false;
    /// `ActivationAfterBlockers$ True`: only during combat after blockers are declared, so only in a combat that has
    /// attackers, from the declare blockers step to the end of combat (the server's phaseRefusal checks it).
    bool afterBlockers = false;
    /// I6: who may activate it, from `Activator$`. Effects read "you" as the player who activated, so the form only
    /// decides permission; the cost and the effect are the activator's.
    enum class Activator
    {
        Controller,          ///< no `Activator$` (or `You`): only the permanent's controller
        AnyPlayer,           ///< `Player`: any player
        Opponents,           ///< `Player.Opponent` / `Opponent`: only an opponent of the controller
        ControllerNotActive, ///< `You.!Active`: the controller, but not during their own turn
        EnchantedController, ///< `Player.EnchantedController`: the controller of the permanent this one is attached to
        Owner,               ///< `Player.Owner`: the owner of the permanent (Personal Incarnation)
    };
    Activator activator = Activator::Controller;
    /// Whether a player may activate it, given their relation to the permanent's controller and the turn.
    bool
    activatorAllows(bool isController, bool isActivePlayer, bool isHostController = false, bool isOwner = false) const;
    QStringList reasons;
    /// The part of `reasons` that only a printed ability gets past: these restrictions were read, but only the
    /// activation of a printed ability enforces them, so a granted or animated line carrying one stays manual.
    QStringList printedOnly;
    /// @param svars the face's SVars, when the caller has them: an `ActivationLimit$` count is then read into
    /// limitText instead of being refused.
    static ActivationRestriction parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
};

/// `ConditionActivationLimit$` (Dragon Whelp: "if this ability has been activated four or more times this turn"):
/// true when @p ability or a link of its SubAbility chain carries one, so the activation must be counted even though
/// the ability has no `ActivationLimit$`.
bool chainReadsActivationCount(const ScriptAbility &ability, const QMap<QString, QString> &svars);

} // namespace rules

#endif
