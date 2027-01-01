#ifndef SERVER_EFFECT_HANDLER_H
#define SERVER_EFFECT_HANDLER_H

#include "effects/resolve_step.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_prompt.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <memory>
#include <optional>

class GameEventStorage;
class Response_ValidTargets;
class LibraryLedger;
namespace effectsupport
{
struct DrawCheckContext;
} // namespace effectsupport
namespace effecthandlers
{
struct ChainLibraryUse;
} // namespace effecthandlers
struct EndStepDuty;
class Server_Arrow;
class Server_Card;
class Server_Game;
class Server_AbstractPlayer;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
struct ScriptAbility;
struct CardFace;
struct ZoneMoveSpec;
struct CopySpec;
} // namespace rules

/**
 * The resolve side of an effect API family (docs/forge-rules.md, "Effect handlers"). The support side is a
 * rules::EffectCheck (libcockatrice/rules/effect_registry.h) registered under the same API names; the
 * resolver only reaches a handler for links that check passed.
 *
 * CardEffectResolver::resolve() asks the registry for each supported link's API before its built-in
 * effects. A handler plans the link without changing anything, the resolver runs every planned effect once
 * the whole chain has been planned, and CardEffectResolver::undo() hands the steps a handler recorded back
 * to it: checkUndo() for every step first, then undo() in reverse order.
 */

/// One target of a link: a player, or a card in the zone EffectPlanContext::targetZone.
struct EffectTarget
{
    Server_Player *player = nullptr;
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr; ///< whose zone the card is in
    QString zone;                        ///< the card's zone (ZoneNames); empty reads as the battlefield
};

class PlannedEffect;

/// What a handler sees while it plans one link. Valid only for the duration of the plan() call.
/// The cards "remembered" across the links of one resolve (Forge `RememberChanged$`, `RememberMilled$`,
/// `Defined$ Remembered`). Planning-time bookkeeping only, like the leaving and damage marks: it lives in the
/// resolver's one plan pass, is never stored past the resolve, and a remembering that a later resolve (imprint,
/// "exiled with", delayed triggers) would read stays manual. The cards are held by pointer: a card keeps its
/// object across zone changes, so a card remembered while it is still in the library is found later in the graveyard.
struct RememberedCards
{
    QList<Server_Card *> cards;
    /// t8-763: what the permanent picked to pay a trigger's sacrifice cost was as it left, for a later link's
    /// `Sacrificed` reference. Planning-time only: a resumed segment has none, and the reference is then Unknown.
    QList<rules::CardFacts> paymentSacrificed;
    /// LKI: what each card a `Destroy | RememberLKI$` remembered was as it left (CR 608.2h), for
    /// `ConditionDefined$ RememberedLKI`. Planning-time only: a resumed segment has none, and the gate then refuses.
    QHash<const Server_Card *, rules::CardFacts> lkiFacts;
    /// VOTE-COUNTS: how many votes each card in `cards` got, when a card vote kept every voted card
    /// (`RememberVotedObjects$ True`); a RepeatEach with `AmountFromVotes$` reads it as `Votes`. Empty otherwise.
    QHash<const Server_Card *, int> voteCounts;
    /// True when such a card vote ran, even if nobody cast a vote (then `voteCounts` is empty).
    bool votedAll = false;
    /// DRAFT-REMEMBER: the effect that conjures the card a `RememberDrafted$ True` Draft remembers. The card does not
    /// exist while the chain is planned, so the next ChangeZone of Remembered folds into this effect instead.
    /// Planning-time only, like the cards; null when no such Draft ran or its card was already moved.
    PlannedEffect *pendingConjure = nullptr;
    /// DRAFT-REMEMBER: the same effect after the move folded into it, until a Cleanup. The card still does not exist,
    /// so a later `Effect | RememberObjects$ RememberedCard` takes it from the effect once that has run (madeTokens).
    PlannedEffect *conjured = nullptr;
    /// Explicit remembered count (e.g. `MoveCounter | RememberPut$ True` remembering how many counters moved);
    /// overrides `cards.size()` for `Remembered$Amount` when set.
    std::optional<int> amount;
    /// An earlier link of this resolve remembered (possibly nothing). A `Defined$ Remembered` link with no earlier
    /// producer reads a remembering from another resolve, which the server doesn't keep, so it is refused.
    bool produced = false;
    /// A link explicitly produced a remembered set even when it held nothing (Bookkeeping's RememberAll$): a pass
    /// frame keeps `produced` when one ran inside it, so a later `IsRemembered` reads a known-empty set, not an
    /// unknown one.
    bool producedExplicitly = false;
    /// The most cards one player discarded in this resolve's RememberDiscarded Discard (Windfall); -1 when none ran.
    int highestDiscarded = -1;
    /// `Count$AFLifeLost`: the life the last LoseLife link of this resolve took (unset: none planned yet).
    std::optional<int> lifeLost;
    bool cleared = false; // F3-4: a `ClearRemembered$ True` Cleanup ran earlier in this chain
    /// W23-6: the players who really discarded at least one card in a `RememberDiscardingPlayers$ True` Discard of
    /// this resolve (`Draw | Defined$ Remembered`). playersProduced says such a Discard ran, even if nobody discarded.
    /// Planning-time only, like the cards; a pause saves their ids.
    QList<Server_Player *> players;
    bool playersProduced = false;
    /// The hands an earlier RevealHand of this resolve showed to the caster (every card they held then), by player.
    /// A count of the targeted player's hand reads one only when it still holds exactly these cards, so a count
    /// never looks into an unrevealed hand.
    QHash<const Server_Player *, QList<Server_Card *>> revealedHands;
    /// The UnlessCost$ of a `RememberDamaged$ True` link was paid, so that link damaged (and remembered) nobody. A
    /// `ConditionPlayerDefined$ Remembered` gate then reads "no player" instead of an unknown memory. Planning-time
    /// only, like the players.
    bool damageSkipped = false;
    /// RAMP-SEARCH: cards an earlier link of this plan already takes out of the library. The library still holds them
    /// while the later links are planned, so each library pick leaves these out.
    QSet<const Server_Card *> movedFromLibrary;
    /// Cards an earlier link of this plan exiles face down, and cards in exile it then turns face up. The card itself
    /// does not show either yet while the later links are planned. Planning-time only; after a pause the card does.
    QSet<const Server_Card *> exiledFaceDown;
    QSet<const Server_Card *> turnedFaceUp;
    /// RAMP-SEARCH: the search that remembered these cards revealed them (`Reveal$ True`), so moving them to the hand
    /// later is announced by name.
    bool revealed = false;
    /// CHOSEN-STATE: the cards a ChooseCard link of this resolve chose (`Defined$ ChosenCard`); chosenProduced says one
    /// ran. Without one, `Defined$ ChosenCard` reads the cards kept on the source permanent from an earlier resolve.
    QList<Server_Card *> chosen;
    bool chosenProduced = false;
    /// CHOSEN-STATE: cards an earlier link of this resolve imprints on the source permanent (`Imprint$ True`,
    /// `ImprintChosen$`); they join the source's imprinted cards once the plan runs, and `Defined$ Imprinted` reads
    /// both.
    QList<Server_Card *> imprinted;
    /// T8-778: a look of this resolve imprinted its unchosen rest (`ImprintRest$`), possibly no card at all. A spell's
    /// `Defined$ Imprinted` then reads a known-empty set rather than refusing.
    bool imprintedProduced = false;
    /// TOKEN-ATEOT: `RememberTokens$`. Groups of tokens an earlier Token link of this resolve makes (Step::tokenGroup).
    /// They do not exist while the chain is planned, so only a link that names the group (PutCounter) reads them;
    /// every other `Defined$ Remembered` refuses while any are pending.
    QList<int> pendingTokenGroups;
    /// IMPRINT-TOKENS: token groups an earlier Token or CopyPermanent link of this resolve `ImprintTokens$ True`
    /// imprints on the source permanent. Before they exist a later `Defined$ Imprinted` reader pauses; on resume they
    /// become this resolve's imprinted cards, so a following link acts only on the tokens this resolve made.
    QList<int> pendingImprintGroups;
    /// How many tokens each pending group makes once the token replacements (Doubling Season) ran, and whether they
    /// enter with counters. Missing for a group a handler other than Token filed.
    QMap<int, int> tokenGroupCounts;
    QSet<int> tokenGroupsWithCounters;
    /// t8-927: for a pending group made by a targeted CopyPermanent, the permanents it copies. The tokens copy their
    /// types, so a `ConditionDefined$ Remembered | ConditionPresent$ Card.<Type>` gate reads these while planning.
    QHash<int, QList<Server_Card *>> predictedTokenSources;
    /// A token group certain to hold at least one token (amass with no Army to put counters on), or -1.
    int certainTokenGroup = -1;
    bool hasCertainTokens() const
    {
        return pendingTokenGroups.contains(certainTokenGroup);
    }
    /// CHOOSE-DIRECTION: what a ChooseDirection link of this resolve picked (true: right); empty when none ran.
    std::optional<bool> chosenRight;
    /// CHOOSE-EVEN-ODD: what a ChooseEvenOdd link of this resolve picked (true: even); empty when none ran.
    std::optional<bool> chosenEvenOdd;
    /// W19-14: the number a ChooseNumber link of this resolve picked (`Count$ChosenNumber`); empty when none ran.
    std::optional<int> chosenNumber;
    /// CHOOSE-TYPE-SPELLS: the creature type a ChooseType link of this resolve chose for an instant or sorcery
    /// (no permanent keeps it); the later links read it as `ChosenType`. Empty when none ran. Dies with the plan.
    std::optional<QString> spellChosenType;
    /// The colour a ChooseColor link of this resolve chose for an instant or sorcery; read as `ChosenColor`.
    std::optional<QString> spellChosenColor;
    /// E7: the card name a NameCard link of this resolve is about to store on its source permanent. The permanent only
    /// takes it when the plan is applied, so the later links read it from here while they are planned (`NamedCard`).
    /// Empty when the link had no name left to choose.
    std::optional<QString> plannedChosenName;
    /// EXCESS-DAMAGE: SVars an earlier link of this resolve computed and stored (DealDamage/Fight `ExcessSVar$`).
    /// Later links read them as amounts (`DigNum$ Excess`, `ConditionCheckSVar$ Excess`); kept across a pause.
    QMap<QString, QString> svars;
    /// Planning-time only: cards an earlier link of this resolve plans to put onto a player's battlefield (e.g., Dig
    /// DestinationZone$ Battlefield) so later links (Pump Defined$ Remembered) find them on the battlefield.
    QHash<const Server_Card *, Server_Player *> enteringBattlefield;
    /// The mana cost each card an earlier link plans to put onto the battlefield will have there (a Clone has the
    /// copied creature's, a daybound card at night none: `no cost`), in Forge form. Unset when it can't be told. A cost
    /// priced from the card reads this, not the card still in its old zone. Planning-time only.
    QHash<const Server_Card *, std::optional<QString>> enteringManaCosts;
    /// #2555: every card an earlier ChangeZone link of this resolve returns from a graveyard to a player's battlefield,
    /// remembered or not, so an AlterAttribute that names the same card (Presumed Dead's "and suspect it") finds it.
    QHash<const Server_Card *, Server_Player *> returningToBattlefield;
    /// M5c: what an earlier Animate link of this resolve makes a card become: its types after the type change and the
    /// Enchant restrictions it gains. A later Attach link judges the animated Aura by them, since the buff that will
    /// carry them only exists once the plan runs.
    QHash<const Server_Card *, QStringList> plannedTypes;
    QHash<const Server_Card *, QStringList> plannedEnchant;
    /// BALANCE: the cards an earlier Balance link of this chain plans to sacrifice or discard, so a later link
    /// (creature after land) does not count a land creature twice. Card ids are only unique per player, so the card
    /// object is the key (it stays the same across zone changes).
    QSet<const Server_Card *> balanceLeaving;
    /// Bookkeeping notes an earlier link of this plan makes (the step only runs after planning): the full set of
    /// players per name, overriding the game's. A cleared name holds an empty set. Planning-time only.
    QHash<QString, QSet<int>> notedPlanned;
};

namespace resolvearms
{
struct ArmLink;
class ArmHandler;
} // namespace resolvearms

struct EffectPlanContext
{
    Server_Game *game = nullptr;
    Server_Player *caster = nullptr;
    const rules::CardScriptLibrary *library = nullptr;
    Server_Card *spell = nullptr; ///< the spell or offered trigger being resolved, on the caster's stack
    /// SVars of the face being resolved, for amounts such as `NumDmg$ X` (effectsupport::amountOf). When null the
    /// spell's active face is used.
    /// Mutable so a `RollDice | ResultSVar$` link can point it at rolledSvars for the links planned after it.
    mutable const QMap<QString, QString> *svars = nullptr;
    Server_Card *sourcePermanent = nullptr; ///< an offered trigger's source, if it is still on the battlefield
    /// #4783: set while the source permanent's own "as this transforms" line is planned: the face it turns to.
    const rules::CardFace *turningTo = nullptr;
    /// The permanent whose entering set an offered trigger off (Defined$ TriggeredCard / TriggeredCardLKICopy), or null
    /// when the resolve isn't such a trigger. A view of the offer's TriggerEventRecord::card
    /// (spell->getOfferedEvent()).
    Server_Card *triggeredCard = nullptr;
    /// COPY-SPELL: the spell an offered SpellCast trigger is about (Defined$ TriggeredSpellAbility), or null. A view of
    /// the offer's TriggerEventRecord::spell.
    Server_Card *triggeredSpell = nullptr;
    /// STACK-OBJECTS: the source spell ability of the offered trigger's event (Defined$ TriggeredSourceSA), or null. A
    /// view of the offer's TriggerEventRecord::sourceSa.
    Server_Card *triggeredSourceSa = nullptr;
    /// Permanents amounts do not count, because the effect is a replacement that applies as they enter (614.12).
    QSet<const Server_Card *> excludeFromBoard;
    QList<Server_Player *> players; ///< the players still in the game
    /// The players a Defined$ value names (You, Player, Opponent, ChosenPlayer...).
    std::function<QList<Server_Player *>(const QString &defined)> definedPlayers;
    /// PLAYER-SUBJECTS S1: what definedresolver::resolvePlayers reads besides the offered trigger on `spell`. Set by
    /// the resolver as it plans; null when the chain has no such player yet.
    Server_Player *chosenPlayer = nullptr;       ///< the player an earlier ChoosePlayer picked
    Server_Player *targetedOwner = nullptr;      ///< the owner of the link's single targeted card
    Server_Player *targetedController = nullptr; ///< whose zone the link's single target is in
    /// The link's one target, read from the caster's arrow; set only when the link has ValidTgts$.
    bool targeted = false;
    Server_Player *targetPlayer = nullptr;
    /// `.TargetedPlayerCtrl` counts over every target player in `targets`, not only the first (set only for a link
    /// rules::tokenCountsTargetedPlayers accepts).
    bool targetedPlayersUnion = false;
    Server_Card *targetCard = nullptr;
    /// What targetCard was on the battlefield, for an amount read after it has left (CR 608.2h: pumps and counters
    /// included). A guarded step sets it from the facts taken while the link was planned; unset otherwise.
    std::optional<rules::CardFacts> targetLastKnown;
    /// What the targeted spell itself targeted while it was on the stack, for `TargetedByTarget$` read by a guarded
    /// step after an earlier link (a Counter) moved that spell. Unset otherwise.
    std::optional<QList<rules::CardFacts>> targetedByTargetLastKnown;
    Server_Player *targetController =
        nullptr; ///< whose zone targetCard is in (the battlefield, unless targetZone says otherwise)
    /// The link's targets as a list: still at most one, the same one as targetPlayer / targetCard. Empty when
    /// the link isn't targeted.
    QList<EffectTarget> targets;
    /// True when the target choices are fully known (the resolver sets it after reading the arrows), so a card
    /// outside the chosen set is known not to be targeted rather than unknown.
    bool targetsKnown = false;
    /// Every target the chain chose before (and, for a targeted link, including) this one, in link order and
    /// without repeats. Forge `Defined$ Targeted` names all of a spell's target choices, not only the nearest
    /// link's ("Destroy target artifact, target creature, target enchantment, and target land"): a later link
    /// reads them here even when the nearest targeted link had none. `ParentTarget` stays the nearest link's.
    QList<EffectTarget> chainTargets;
    /// The zone targetCard is in (ZoneNames): the battlefield, or another zone the handler named in targetZones().
    QString targetZone;
    /// The card an earlier targeted link of the chain chose (`ParentTargeted$CardPower`,
    /// `ParentTargeted$CardManaCost`), read while still where the plan found it. Null when there is none or it was not
    /// a card. Planning-time only.
    Server_Card *parentTargetCard = nullptr;
    Server_Player *parentTargetController = nullptr;
    /// Every target of the parent link (the latest targeted link before this one), cards and players, in order.
    QList<EffectTarget> parentTargets;
    /// Power a card gains or loses from counters earlier links of this resolve plan to put on it (their steps have
    /// not run yet, so the card's power on the board is still the old one). Null: no change.
    std::function<int(const Server_Card *)> plannedPowerDelta;
    /// What earlier links of this resolve plan to add to a card's power and toughness (+1/+1 and -1/-1 counters put
    /// on it, and Pump buffs on it), added to the P/T the board shows. A fight reads both before its steps run.
    /// @p gainsOnly skips the counters a link takes off (the lethal pass counts those apart). Null: no change.
    std::function<void(const Server_Card *, int &power, int &toughness, bool gainsOnly)> plannedPtDelta;
    /// Every arrow the caster drew from the spell, as drawn (not only the one the link's target came from).
    /// Valid only during plan(); arrows are deleted when their cards move.
    QList<Server_Arrow *> arrows;
    /// What earlier links of this resolve already planned, so a handler doesn't act on a card twice. Marking is
    /// planning-time bookkeeping only: nothing is stored, and the context is rebuilt on every resolve.
    /// The remembered cards of this resolve; null in a context built for a valid-target query.
    RememberedCards *remembered = nullptr;
    /// Tokens the earlier links of this resolve already plan to create, across every link and handler. A handler
    /// that creates tokens starts its plan from it (effectsupport::TokenPlan::total) and writes the new total back,
    /// so the cap counts the whole resolve. Null in a context built for a valid-target query.
    int *tokensPlanned = nullptr;
    /// Q5b: the next free token group id of this resolve. A handler whose tokens a later link reads takes one (and
    /// adds it to remembered->pendingTokenGroups). Null in a context built for a valid-target query.
    int *nextTokenGroup = nullptr;
    /// What the tokens of earlier Token links will be on the battlefield (one entry per token), so a count evaluated
    /// later in the same resolve sees them. Fewer entries than *tokensPlanned means some tokens (a copy, a played
    /// token) are not modelled, and a board count after them can't be trusted. Null in a valid-target query.
    QList<rules::CardFacts> *plannedTokenFacts = nullptr;
    /// Counters (Forge type name -> amount) that earlier links of this resolve already plan to put on the source
    /// permanent, so a later `Count$CardCounters.TYPE` amount sees them (an ability that adds a counter and then
    /// adds that many mana). Null when the resolve plans none.
    std::function<QMap<QString, int>()> plannedSourceCounters;
    /// t8-796b: counters of a player kind (lower-case name) that earlier links of this resolve plan to put on (or, as a
    /// payment, take from) a player, so a later `Count$YourCountersEnergy` bound or a Subtract payment sees them.
    std::function<int(const Server_Player *, const QString &kind)> plannedPlayerCounters;
    std::function<bool(const Server_Card *)> isLeaving; ///< a card an earlier link sends off the battlefield
    /// A4: isLeaving, false when the context was built without one (a replacement body's), so a bare call can't throw.
    bool leaving(const Server_Card *c) const
    {
        return isLeaving && isLeaving(c);
    }
    /// A card that is on the battlefield now and no earlier link of this resolve sends away (null-safe).
    bool staysOnBattlefield(const Server_Card *c) const
    {
        return c && c->getZone() && c->getZone()->getName() == QLatin1String(ZoneNames::TABLE) && !leaving(c);
    }
    /// Where a leaving card goes (ZoneNames), or empty when no link planned a zone move for it. A card an earlier
    /// link sends away is skipped by a later link that would move it from the battlefield (CR 608.2c, 400.7).
    std::function<QString(const Server_Card *)> leavingDestination;
    /// Forgets a leaving mark: an earlier link returned the card, so it is a new object (CR 400.7) later links may
    /// move.
    std::function<void(const Server_Card *)> unmarkLeaving;
    /// A permanent an earlier link of this resolve sends away and brings back: later links mean the card that returns.
    std::function<bool(const Server_Card *)> comesBack;
    /// @p c as the permanent a step planned now acts on, so the step can follow it through a control change
    /// (battlefieldHolder). Not recorded when it is no permanent now, or when the resolve itself brings it back.
    RememberedObject plannedPermanent(Server_Card *c) const
    {
        const bool permanent = c && c->getZone() && c->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        return permanent && !(comesBack && comesBack(c)) ? recordObject(c) : RememberedObject{};
    }
    std::function<void(const Server_Card *, const QString &destination)>
        markLeaving; ///< records that this link does so
    /// A card an earlier link of this resolve exiles from a graveyard. Kept apart from isLeaving: such a card may still
    /// be named by a later link (Dimir Doppelganger copies it), it only can't be exiled again to collect evidence.
    std::function<bool(const Server_Card *)> isExiledFromGrave;
    std::function<void(const Server_Card *)> markExiledFromGrave; ///< records that this link does so
    std::function<bool(const Server_Card *)> isDamaged;           ///< a card an earlier link damages
    std::function<void(Server_Card *, int amount)> markDamaged;   ///< records damage this link deals
    std::function<void(Server_Card *)> markDeathtouchDamage;      ///< records damage this link deals with Deathtouch
    /// One hit of a simultaneous damage batch a handler deals through the shared damage planner (Fight, EachDamage):
    /// @p source deals @p amount to the permanent @p card or, with a null card, to @p player.
    struct DamageBatchHit
    {
        const Server_Card *source = nullptr;
        bool sourceMine = true; ///< the source is the caster's
        Server_Card *card = nullptr;
        Server_Player *player = nullptr;
        int amount = 0;
    };
    /// Plans @p hits through the damage planner (CR 120.3: prevention, replacement, shields, doubling, counters,
    /// lifelink, excess damage), one hit per source/victim pair, appending the steps to @p steps (they carry the
    /// link's guard). Returns the refusal, or empty; with @p asking set a question is open (return an empty string).
    /// Null in a context that has no planner.
    std::function<QString(const QList<DamageBatchHit> &hits,
                          const rules::ScriptAbility &link,
                          QList<resolvearms::Step> &steps,
                          bool &asking)>
        dealDamage;
    /// `ReplaceDyingDefined$` on a handler link (Fight): notes at plan time that the creature is exiled instead of
    /// dying this turn, so the lethal-damage pass planned after the links exiles it. Planning state only (Branch arms
    /// snapshot it); the buff that makes it so for later deaths is the handler's own effect.
    std::function<void(Server_Card *)> markDyingExile;
    /// EXCESS-DAMAGE: records an SVar this link computes (`ExcessSVar$`) so the links after it can read it.
    std::function<void(const QString &name, const QString &value)> setSVar;
    /// Asks the caster (or a named responder) a question, with the same stateless re-plan as the resolver's own
    /// choices (docs/forge-rules.md, "Prompt protocol"): returns true with the chosen option keys when the
    /// question was answered earlier. When it returns false plan() must stop and return an empty string; the
    /// resolver then reports the question, or the refusal for a stale answer, and nothing has changed. Questions
    /// are asked in plan order, so a handler must ask the same ones in the same order every time.
    std::function<bool(const PromptSpec &spec, QStringList &keys)> ask;
    /// The steps the resolve has planned before this link (the link's own are not in it yet); null in a context built
    /// for a valid-target query.
    const QList<resolvearms::Step> *plannedSteps = nullptr;
    /// Splits @p total among @p hit one at least each, through the DIVIDE prompt (the one divided damage uses): true
    /// with @p split filled when answered, false when the question is pending (return an empty string then).
    std::function<bool(const QList<EffectTarget> &hit, int total, const QString &what, QList<int> &split)> divideAmong;
    /// PROMPT-AFTER: the cards earlier Draw links of this plan will put into each hand (still in the library now).
    const QHash<const Server_Player *, QList<Server_Card *>> *plannedDrawn = nullptr;
    /// How many cards earlier Mill and Draw links of this plan take off the top of each library.
    const QHash<const Server_Player *, int> *libraryTaken = nullptr;
    /// Players whose draw a replacement body of an earlier link replaced: their libraries can't be read ahead.
    QSet<const Server_Player *> *libraryBodyRan = nullptr;
    /// Libraries a replacement body of an earlier link may have used, so their tops can't be remembered: the ones its
    /// links use, or every player's when the server can't tell (ChainLibraryUse::used).
    QSet<const Server_Player *> *libraryTouched = nullptr;
    /// B4: the ledger that owns the four pointers above (they point into it); null where no plan keeps one.
    LibraryLedger *libraryPlan = nullptr;
    /// #2054: what the Draw and Mill links of replacement bodies already planned in this resolve take, per player. A
    /// draw adds to it and its draw check reads it; null where no plan keeps one.
    effecthandlers::ChainLibraryUse *chainUse = nullptr;
    /// A Draw planned inside a replacement body: fills the draw check for one drawer with what the body's chain already
    /// used (the lines it came from, how deep it is, the cards earlier links took). Empty outside a body.
    std::function<void(const Server_Player *, effectsupport::DrawCheckContext &)> bodyDrawCheck;
    /// #3109: the cards earlier Discard links of this plan take from a hand (still there now, or drawn by the plan).
    const QSet<const Server_Card *> *plannedDiscarded = nullptr;
    /// #2906: the player who will control a stack object once the earlier links of this plan have run (a ControlSpell
    /// hands the spell over). A later link that judges the spell's new targets "for its controller" reads it through
    /// spellControllerAfterPlan(), not the stack the spell still sits on while planning.
    QHash<const Server_Card *, Server_Player *> *plannedSpellController = nullptr;
    /// Who controls @p spell once the earlier links of this plan ran: the player a planned ControlSpell hands it to,
    /// else @p holder (the stack it sits on now). The one place that reads the ledger. Its arrows stay with the
    /// holder until the effect runs.
    [[nodiscard]] Server_Player *spellControllerAfterPlan(const Server_Card *spell, Server_Player *holder) const
    {
        return plannedSpellController && plannedSpellController->contains(spell) ? plannedSpellController->value(spell)
                                                                                 : holder;
    }
    /// ask() for a question whose options include one of those cards, so its draw can no longer be taken back.
    std::function<bool(const PromptSpec &spec, QStringList &keys)> askRevealingDraw;
    /// One-shot Effect enter-as-a-copy lines an earlier enter batch of this resolve already used up (the Effect
    /// itself retires only when that batch commits, so later batches in the same plan must leave it out).
    QSet<int> *plannedEffectCopyIds = nullptr;
    /// The face's SVars plus the results this resolve's rolls stored; null until one does. Planning-time only.
    mutable std::shared_ptr<const QMap<QString, QString>> rolledSvars;
    /// CR 702.131c: an instant/sorcery with Ascend whose caster controls 10+ permanents projects city's blessing
    /// during planning before the resolve grants it.
    bool plannedAscend = false;
    /// An earlier link of this plan moves remembered cards to where the planning board doesn't show them, so an amount
    /// that counts remembered cards in a zone can't be read yet: it is refused, never counted as zero.
    bool rememberedMoved = false;
    /// Set to true when an amount counts cards inside a library (PromptCursor::readLibraryCards); may be null.
    bool *readLibraryCards = nullptr;
    /// Fill each battlefield card's owner (`Permanent.TargetedPlayerOwn` and the like) from the owner the server
    /// records on the card. Off by default: most reads don't ask who owns a permanent.
    bool resolveCardOwners = false;
    /// C1-10: another link of this resolve (before this one) already draws from or changes a library, or one after
    /// it reads or changes one. A handler that plans a replaced draw passes these on, so a Dig body that reads the real
    /// top of the library is refused when another link would make those cards stale.
    bool libraryChangedBefore = false;
    bool libraryTouchedLater = false;
    /// Another link of the resolve's chain comes after this one (set by the resolver while it plans each link).
    bool linkFollows = false;
    /// P1b: the resolver may pause right after this link's effects and plan the next link against the board they
    /// leave (the chain is a plain list and this link runs unconditionally). A handler whose second half reads what
    /// its first half changed (a connive's discard reads the drawn card) returns that half as a continuation then.
    bool canPauseAfter = false;
    /// PLANNED-LINK: this link's index in the resolve's expanded chain. A RepeatEach pass or a Repeat loop plans
    /// the same link once per iteration, so a draw kept for a replan is keyed by this and every planned invocation
    /// draws its own value. Stable across replans of one resolve (the expansion is deterministic); -1 outside one.
    int plannedLinkIndex = -1;
    /// True while planning a token-fight RepeatEach pass body the resolver defers as a group (all tokens first, then
    /// the fights, then their lethal-token aftermath): only there can a token that dies in its fight be destroyed.
    bool tokenFightDeathModeled = false;
    /// When set, a Choose link without its own chooser asks this player instead of the one resolving (t8-411: an
    /// Equipment's controller makes its `Event$ Attached` choice even when another player's effect attaches it).
    int promptResponderId = -1;
    /// A LosesGame link planned with this set concedes the losers without offering the choice (a replacement that
    /// says "if you can't, you lose the game": declining isn't allowed).
    bool mandatoryGameLoss = false;
    /// Count$ResolvedThisTurn, fixed when the resolve began: a resolve that pauses and goes on is one resolution, and
    /// its first part already counted it on the source. Unset: worked out from the source.
    std::optional<int> resolutionNumber;

    /// The name a buff, effect or notice shows as its source: the resolving spell's name, or empty when there is
    /// no spell or it is face down (its real name must not reach other players).
    QString sourceLabel() const;
    /// sourceLabel(), or @p fallback when that is empty (for text that must read as a sentence).
    QString sourceLabelOr(const QString &fallback) const;
    resolvearms::ArmLink *arm = nullptr; ///< set only while an arm handler plans a built-in link
};

/// Who puts counters and with what, as the counter lines read it. @p placer: the player who puts them (null: the
/// permanent's controller). @p ability: the spell or ability on the stack that puts them (null: none does).
/// @p trigger: a triggered ability that never goes on the stack puts them (renown, backup); its keyword.
struct CounterCause
{
    const Server_Player *placer = nullptr;
    const Server_Card *ability = nullptr;
    std::optional<QString> trigger;
};

/// One board change a handler planned. Runs after every link of the chain has been planned.
class PlannedEffect
{
public:
    virtual ~PlannedEffect() = default;
    /// The player resolving and the spell or ability being resolved, for the counter lines judged as the effect runs.
    /// Set by plan() through CauseScope; empty for an effect no spell or ability makes.
    CounterCause cause;
    /// Makes the change through the ordinary primitives (so clients see normal events) and appends what
    /// undo needs to @p undoSteps: steps of kind ResolveUndoStep::Handler with `handler` set to the family.
    virtual void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) = 0;
    /// F3-1: runs once after every step of the resolve (segment) has run, for state that a later link of the same
    /// resolve may have moved on from (an imprinted card a later ChangeZone moved). Nothing for undo to record.
    virtual void finish()
    {
    }
    /// t8-796b: how many counters of @p kind (lower-case: energy, poison, ...) this effect will put on (or, negative,
    /// take from) @p player, so a later link of the same resolve reads them as already there.
    virtual int plannedPlayerCounter(const Server_Player *player, const QString &kind) const
    {
        Q_UNUSED(player)
        Q_UNUSED(kind)
        return 0;
    }
    /// Q5b: the group this effect files the tokens it makes under (RememberTokens$): a later link of the resolve that
    /// reads `Defined$ Remembered` finds them there, as it finds a Token link's. -1: none.
    int tokenGroup = -1;
    /// Hands an effect the tokens made so far, by group, just before it runs (they exist only once the plan runs).
    virtual void bindTokens(const QHash<int, QList<Server_Card *>> &made)
    {
        Q_UNUSED(made)
    }
    /// DRAFT-REMEMBER: a following `ChangeZone | Origin$ Hand | Defined$ Remembered` link folds into the effect that
    /// conjures the card: it is made in @p zoneName (a ZoneNames name) instead of the hand, tapped when @p tapped.
    /// False when the effect makes nothing a move can fold into.
    virtual bool foldConjureMove(const QString &, bool)
    {
        return false;
    }
    /// The tokens execute() made, once it has run; the resolver files them under tokenGroup.
    [[nodiscard]] virtual QList<Server_Card *> madeTokens() const
    {
        return {};
    }
};

/// What plan() produced for one link.
struct EffectPlan
{
    QList<std::shared_ptr<PlannedEffect>> effects;
    /// Shared step kinds (Draw, Life, Mill, NamedCounter, ...) the handler plans instead of an effect. The resolver
    /// appends them after `effects` and gives them the link's guard and, where the link's amount counts what an earlier
    /// link changes, its late amount, as it does for a built-in step. Planned like a built-in step: as if it runs.
    QList<resolvearms::Step> steps;
    /// Whether the link counts as a supported effect (a resolve with none is refused as "not automated").
    bool counts = true;
    /// The handler moves the resolving spell itself (an Aura goes to the battlefield), so the resolver neither
    /// sends it to the graveyard nor brings it back from there on undo; the handler's undo returns it to the stack.
    bool placesSpell = false;
    /// CY3: a link the resolver inserts right after this one and pauses before (Level 3), so its
    /// plan reads the live hand the effects above leave behind. The link outlives the pause, so it names players and
    /// cards by id only.
    std::optional<rules::ScriptAbility> continuation;
    /// Why the resolve is refused when it cannot pause before the continuation (a chain that is not a plain list, a
    /// warning, a branch). Used only when `continuation` is set.
    QString continuationRefusal;
    /// Nothing after this link runs in this game (RestartGame: the rest of the chain is the new game's start). The
    /// resolver drops the links that follow.
    bool endsChain = false;
};

/// Sets PlannedEffect::cause on the effects one plan() appends to its EffectPlan, however it returns.
class CauseScope
{
public:
    CauseScope(const EffectPlanContext &ctx, EffectPlan &_plan)
        : plan(_plan), cause{ctx.caster, ctx.spell}, first(_plan.effects.size())
    {
    }
    ~CauseScope()
    {
        for (qsizetype i = first; i < plan.effects.size(); ++i) {
            plan.effects.at(i)->cause = cause;
        }
    }
    Q_DISABLE_COPY_MOVE(CauseScope)

private:
    EffectPlan &plan;
    const CounterCause cause;
    const qsizetype first;
};

class EffectHandler
{
public:
    virtual ~EffectHandler() = default;
    /// The family name recorded in ResolveUndoStep::handler; unique among handlers.
    [[nodiscard]] virtual QString family() const = 0;
    /// The Forge APIs this handler resolves.
    [[nodiscard]] virtual QStringList apis() const = 0;
    /// Plans @p link without changing anything. Returns the reason the whole resolve is refused, or an empty
    /// string with @p out filled.
    virtual QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const = 0;
    /// The zones (ZoneNames) a card target of this handler's links may be in. Defaults to the battlefield only.
    /// Cards in the other zones named here pass the resolver's target check and the valid-target query with the
    /// same selector (`ValidTgts$`) matching as battlefield cards, and the controller is the zone's player.
    [[nodiscard]] virtual QStringList targetZones() const;
    /// targetZones() for one link: a family whose links differ in where the target is chosen (`TgtZone$`) narrows it
    /// here. A list that does not name the battlefield excludes it.
    [[nodiscard]] virtual QStringList targetZonesFor(const rules::ScriptAbility &) const
    {
        return targetZones();
    }
    /// Whether this family resolves @p link. A family registered for an API it covers only in part (a RemoveCounter
    /// with a kind pick) says no for the rest, and the built-in effect resolves those.
    [[nodiscard]] virtual bool handles(const rules::ScriptAbility &) const
    {
        return true;
    }
    /// Whether plan() acts on every entry of EffectPlanContext::targets. A family that doesn't is refused when its
    /// link has several arrows, because it would act on the first one only.
    [[nodiscard]] virtual bool multipleTargets() const
    {
        return false;
    }
    /// Whether @p link, run in the body of a replaced draw, leaves every library as it is. A family that doesn't say so
    /// counts as using all of them, unless replacement_body.cpp reads the link's API itself.
    [[nodiscard]] virtual bool leavesLibrariesAlone(const rules::ScriptAbility &) const
    {
        return false;
    }
    /// Answers the valid-target query for @p link of @p spell itself, for targets the generic query can't list.
    /// Returns true when it filled @p out (status included); false leaves the query to the generic code.
    /// @p ctx has no targets, arrows or callbacks: it is built for the query, not a resolve.
    virtual bool legalTargets(const rules::ScriptAbility &link,
                              const EffectPlanContext &ctx,
                              const Server_Card *spell,
                              Response_ValidTargets &out) const;
    /// Undo, phase 1: the reason @p step can't be undone now, or an empty string. Changes nothing.
    /// Being removed: the state delta undoes a resolve (docs/undo-authority.md).
    virtual QString checkUndo(Server_Game * /*game*/, const ResolveUndoStep & /*step*/) const
    {
        return {};
    }
    /// Undo, phase 2: reverses @p step. Only called after checkUndo() passed for every step of the record.
    virtual void undo(Server_Game * /*game*/, const ResolveUndoStep & /*step*/, GameEventStorage & /*ges*/) const
    {
    }
};

/**
 * Effect handlers by API and by family. Every family registers in the constructor (effect_handler.cpp), one line
 * each, and nothing changes the registry afterwards: games on several threads read it without a lock. A handler is
 * shared by all those games too, so it keeps nothing of its own. Only tests add and remove handlers, through
 * EffectHandlerTestAccess.
 */
class EffectHandlerRegistry
{
public:
    static const EffectHandlerRegistry &instance();

    [[nodiscard]] const EffectHandler *find(const QString &api) const;
    [[nodiscard]] const EffectHandler *findFamily(const QString &family) const;
    /// The plan arm for @p api: asked for a link no registered handler covers (find() is null or handles() says no).
    [[nodiscard]] const resolvearms::ArmHandler *findArm(const QString &api) const;
    /// Every API a handler is registered for (what a guard test must cover).
    [[nodiscard]] QStringList apis() const;

private:
    friend struct EffectHandlerTestAccess; // tests/movecard_tests/effect_handler_test_access.h
    EffectHandlerRegistry();
    /// Registers @p handler for each of its APIs and its family, replacing earlier registrations.
    void add(const std::shared_ptr<const EffectHandler> &handler);
    /// Drops the handler of @p family and its APIs.
    void remove(const QString &family);
    QHash<QString, std::shared_ptr<const EffectHandler>> byApi;
    QHash<QString, std::shared_ptr<const EffectHandler>> byFamily;
    void addArm(const std::shared_ptr<const resolvearms::ArmHandler> &arm);
    QHash<QString, std::shared_ptr<const resolvearms::ArmHandler>> armByApi;
};

/// Helpers handler files share with the resolver.
namespace effecthandlers
{
/// The player with @p playerId if they are still in the game (not conceded), else nullptr.
Server_Player *findLivePlayer(Server_Game *game, int playerId);
/// A card's name for a notice everyone sees; a face-down card's name is hidden.
QString nameOf(const Server_Card *card);
/// The name a buff or effect shows for @p source as its source: the card's name, empty when there is none or it is
/// face down (CR 708.2). EffectPlanContext::sourceLabel() is this applied to the resolving spell.
QString sourceLabelOf(const Server_Card *source);
/// Leaves a notice's card_id unwritten (the protobuf default), as opposed to writing -1.
constexpr int kNoticeCardIdUnset = std::numeric_limits<int>::min();
/// Builds an Event_GameLogNotice: type, card name and reason are always written; card_id only when @p cardId is not
/// kNoticeCardIdUnset, value only when @p value is set, zone_name only when @p zone is not empty. Written this way
/// so a converted hand-built notice stays byte-identical.
Event_GameLogNotice makeNotice(Event_GameLogNotice::NoticeType type,
                               const QString &cardName,
                               const QString &reason = {},
                               std::optional<int> value = std::nullopt,
                               int cardId = kNoticeCardIdUnset,
                               const char *zone = nullptr);
/// makeNotice() queued for everyone through @p ges, tagged with @p playerId.
void notice(GameEventStorage &ges,
            int playerId,
            Event_GameLogNotice::NoticeType type,
            const QString &cardName,
            const QString &reason = {},
            std::optional<int> value = std::nullopt,
            int cardId = kNoticeCardIdUnset,
            const char *zone = nullptr);
/// A Handler undo step for @p family on one card (the shared header every handler step starts with).
ResolveUndoStep handlerStep(const QString &family, int playerId, int cardId);
/// Adds end-of-turn buffs for a caller that records their undo itself (they join a step it already builds, its own
/// record, or there is no undo list at all). A caller with an undo list and no such step uses addBuffsWithUndo.
void addBuffsRecordedByCaller(Server_Game *game, const QList<EndOfTurnBuff> &buffs);
namespace detail
{
/// The raw add, for putting back the buffs an undo restores (they keep their timestamps).
void addEotBuffs(Server_Game *game, const QList<EndOfTurnBuff> &buffs);
} // namespace detail
/// Adds end-of-turn buffs and appends the Handler undo step that removes exactly them again (addedBuffs). The step
/// names the first buff's player and card; @p buffs must not be empty.
ResolveUndoStep &addBuffsWithUndo(Server_Game *game,
                                  const QList<EndOfTurnBuff> &buffs,
                                  const QString &family,
                                  QList<ResolveUndoStep> &undoSteps);
/// addBuffsWithUndo for any step kind: adds @p buffs and appends a step of @p kind (default EotBuff, the framework's
/// own undo) whose addedBuffs are exactly them; a Handler step also names @p family. @p buffs must not be empty.
ResolveUndoStep &addEotBuffsWithUndo(Server_Game *game,
                                     const QList<EndOfTurnBuff> &buffs,
                                     QList<ResolveUndoStep> &undoSteps,
                                     ResolveUndoStep::Kind kind = ResolveUndoStep::EotBuff,
                                     const QString &family = {});
/// Whether the game already holds an end-step duty for (@p playerId, @p cardId); a non-empty @p source narrows it to
/// the duties that name that source.
bool hasEndStepDuty(const Server_Game *game, int playerId, int cardId, const QString &source = {});
/// Adds @p duty unless its permanent already has one (a second pump or move on the same permanent leaves the first
/// duty and its undo alone), and then appends the EotBuff step whose undo drops it. Returns whether it was added.
bool addEndStepDutyWithUndo(Server_Game *game, const EndStepDuty &duty, QList<ResolveUndoStep> &undoSteps);

/// A library search (SEARCH-S3, effects/library_search_handler.cpp): the untargeted `ChangeZone` out of the caster's
/// own library, which ZoneHandler hands over. Returns the refusal reason, or an empty string with @p out filled.
QString planLibrarySearch(const rules::ScriptAbility &link,
                          const rules::ZoneMoveSpec &spec,
                          const EffectPlanContext &ctx,
                          EffectPlan &out);
/// The reason a ChangeZone undo step of a library search can't be undone, else an empty string: a search whose move
/// steps were recorded is undone by them, a marker-only one (its shuffle was not kept) is refused.
QString libraryUndoRefusal(const ResolveUndoStep &step);
/// RAMP-SEARCH: the cards an earlier link remembered move out of the caster's library (`Defined$ Remembered`, `Origin$
/// Library`), to the battlefield or the hand, optionally gated by `ConditionPresent$` on the remembered cards, and
/// `ForgetChanged$` drops them from the remembered set. Returns the refusal reason, or an empty string with @p out
/// filled.
QString planLibraryRemembered(const rules::ScriptAbility &link,
                              const rules::ZoneMoveSpec &spec,
                              const EffectPlanContext &ctx,
                              EffectPlan &out);
/// CHANGEZONE-STATIC: appends to @p out the permanent animation a `StaticEffect$` SVar names, for @p cards once they
/// are on the battlefield (ChangeZone and ChangeZoneAll share it). @p moved, when set, are the cards a move of this
/// plan really moved, so only those get it. Returns the refusal reason, or an empty string.
QString planStaticEffectBuff(const rules::ZoneMoveSpec &spec,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards,
                             EffectPlan &out,
                             std::shared_ptr<QSet<const Server_Card *>> moved = nullptr);
/// `DB$ Shuffle` (library_search_handler.cpp): the player `Defined$` names shuffles their library (the caster by
/// default, or the player a `ValidTgts$ Player` target names).
std::shared_ptr<const EffectHandler> makeShuffleHandler();
/// Why a card can't be put onto the battlefield automatically (an Aura, counters, a veto), or an empty string
/// (effects/zone_handler.cpp). Handlers that put such a card onto the battlefield emit emitManualEnterNotice so players
/// resolve the manual part by hand.
/// @p attaching: the card is being attached to a host as it enters (an Aura's `Enchant` is then not left to players).
QString entersBattlefieldReason(const EffectPlanContext &ctx, const Server_Card *card, bool attaching = false);
/// CHANGEZONE-ATTACHED: why @p card can't enter the battlefield attached to @p host (on @p hostController's
/// battlefield), or an empty string (effects/zone_handler.cpp). @p enterFace, when set, is the face the card enters
/// with (a transformed return), whose types and `Enchant` restriction are the ones that matter. @p unsure, when set,
/// tells a host the server can't judge (true) from one the rules forbid (false).
QString attachedToRefusal(const EffectPlanContext &ctx,
                          Server_Card *card,
                          Server_Player *owner,
                          Server_Card *host,
                          Server_Player *hostController,
                          const rules::CardFace *enterFace = nullptr,
                          bool *unsure = nullptr);
/// CANTATTACH: why a `Mode$ CantAttach` static ("can't be equipped", "can be attached only to a legendary creature")
/// stops @p card, about to enter under @p enterer's control with @p enterFace, from entering attached to @p host, or an
/// empty string (effects/attach_handler.cpp). @p unsure is set when the server can't tell.
QString enteringCantAttachRefusal(const EffectPlanContext &ctx,
                                  const Server_Card *card,
                                  const rules::CardFace *enterFace,
                                  Server_Player *enterer,
                                  const Server_Card *host,
                                  bool *unsure = nullptr);
/// Attaches @p card, just entered on @p enterer's battlefield, to @p host and logs it for @p logPlayer. Does nothing
/// when either card is no longer where it was planned.
void attachEnteredCard(GameEventStorage &ges,
                       Server_Player *enterer,
                       Server_Player *logPlayer,
                       Server_Card *card,
                       Server_Card *host,
                       Server_Player *hostController);
/// Emits Event_GameLogNotice::CARD_PARTIALLY_RESOLVED for @p card on the battlefield with manual follow-up @p reason.
void emitManualEnterNotice(GameEventStorage &ges, int casterPlayerId, const Server_Card *card, const QString &reason);

/// t8-438b: a planned effect that creates @p amount token copies of the battlefield permanent @p copied under
/// @p controller's control (Mirrormind Crown, Moonlit Meditation: "create that many tokens that are copies of equipped
/// creature"). Null with @p reason set when the permanent can't be copied by the server.
std::shared_ptr<PlannedEffect> makeCopyTokensOfPermanent(const rules::CardScriptLibrary &library,
                                                         Server_Player *controller,
                                                         Server_Card *copied,
                                                         int amount,
                                                         QString *reason);
/// Undo step for a temporary copy that @p card ended (its duration or its source's presence lapsed); undo puts the
/// copy back when the resolve that ended it is taken back.
ResolveUndoStep makeTempCopyEndedStep(const Server_Card *card, int playerId);

/// Stores a ChooseType / ChooseColor answer on @p card (a permanent on @p controller's battlefield) and appends the
/// undo step (the Choose effect, and a card entering with a choice).
void applyChoice(Server_Card *card,
                 Server_Player *controller,
                 bool isColor,
                 const QString &value,
                 GameEventStorage &ges,
                 QList<ResolveUndoStep> &undoSteps);

/// N3: stores a NameCard answer (@p value is the card's own name) on @p card and appends the undo step.
void applyCardName(Server_Card *card,
                   Server_Player *controller,
                   const QString &value,
                   GameEventStorage &ges,
                   QList<ResolveUndoStep> &undoSteps);

/// t8-765: stores "Odd" or "Even" as chosen as @p card entered and appends the undo step.
void applyChosenParity(Server_Card *card,
                       Server_Player *controller,
                       const QString &parity,
                       GameEventStorage &ges,
                       QList<ResolveUndoStep> &undoSteps);
/// Stores the named mode chosen as @p card entered (`ChosenMode<Name>`), shows it in the annotation like the other
/// choices and appends the undo step.
void applyChosenMode(Server_Card *card,
                     Server_Player *controller,
                     const QString &mode,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &undoSteps);
/// "As it enters, choose <one of these names>": the answer's key is the name (EtbChooseSpec::modeSvars).
PromptSpec enterModePrompt(const rules::EtbChooseSpec &spec,
                           const rules::CardFace &face,
                           int responderId,
                           const QString &cardName);
/// t8-765: the odd-or-even question asked as a permanent enters; the answer's key is "Odd" or "Even".
PromptSpec enterEvenOddPrompt(int responderId, const QString &cardName);
/// "As it enters, choose left or right": keys "Left" / "Right"; the permanent keeps it (applyChosenParity's slot).
PromptSpec enterDirectionPrompt(int responderId, const QString &cardName);
/// t8-742: stores the number named as @p card entered and appends the undo step. A @p secret one is not published.
void applyChosenNumber(Server_Card *card,
                       Server_Player *controller,
                       int value,
                       bool secret,
                       GameEventStorage &ges,
                       QList<ResolveUndoStep> &undoSteps);

/// t8-742: the question for an enters-with-a-number line: one option per number in range, or a typed amount when the
/// line sets no upper bound. Either way the answer's one key is the number.
PromptSpec enterNumberPrompt(const rules::EtbChooseSpec &spec, int responderId, const QString &cardName);

/// Resolve on a permanent spell: moves @p spell from @p caster's stack to their battlefield and appends the undo
/// step. Returns false, having changed nothing, when the spell is no longer on the stack
/// (effects/permanent_handler.cpp).
bool enterPermanentSpell(Server_Game *game,
                         Server_Player *caster,
                         Server_Card *spell,
                         GameEventStorage &ges,
                         QList<ResolveUndoStep> &undoSteps);

/// KW-MUTATE (CR 702.140): merges @p spell from @p caster's stack into @p host (over or under) and appends the undo
/// step. False, having changed nothing, when the spell isn't on the stack or the merge is refused (@p reason says why).
bool mergeSpellIntoHost(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        Server_Player *caster,
                        Server_Card *spell,
                        Server_Card *host,
                        bool over,
                        GameEventStorage &ges,
                        QList<ResolveUndoStep> &undoSteps,
                        QString *reason = nullptr);

/// The undo step for a permanent spell that @p moverId moved from their stack onto a battlefield with a plain move
/// (the card is already there; @p stackIndex and @p globalIndex are its slots on the stack before the move).
/// Undo takes it back to @p moverId's stack (effects/permanent_handler.cpp).
ResolveUndoStep
movedPermanentSpellStep(Server_Game *game, int moverId, const Server_Card *spell, int stackIndex, int globalIndex);

/// W10-AURA-ATTACH: the `SP$ Attach | ValidTgts$ <Enchant>` link an Aura spell with only `K:Enchant:` resolves as
/// (303.4a). False, leaving @p link alone, when @p face isn't an Aura, enchants a player, has several Enchant
/// keywords, or the restriction isn't one the server reads (effects/permanent_handler.cpp).
bool auraSpellLink(const rules::CardFace &face, rules::ScriptAbility &link);

/// Built-in families, one file each under effects/.
std::shared_ptr<const EffectHandler> makeTapUntapHandler();
std::shared_ptr<const EffectHandler> makeTapUntapAllHandler();
std::shared_ptr<const EffectHandler> makeDayTimeHandler();
/// The markers a vote plans (voteexpand): `VoteDone | VoteReveal$ ...` before its branches tells the table the votes,
/// and `VoteDone | VoteResults$ ...` after them notes the finished vote for Mode$ Vote.
std::shared_ptr<const EffectHandler> makeVoteDoneHandler();
std::shared_ptr<const EffectHandler> makeRestartGameHandler();
std::shared_ptr<const EffectHandler> makeChangeSpeedHandler();
/// Bookkeeping notes (`NoteCardsFor$` / `ClearNotedCardsFor$`): the undo-only family of the effect below.
std::shared_ptr<const EffectHandler> makeNotedPlayersHandler();
/// Notes @p playerIds under @p name when the plan runs, after dropping the name's old players when @p clear.
std::shared_ptr<PlannedEffect>
makeNotedPlayersEffect(Server_Game *game, const QString &name, const QList<int> &playerIds, bool clear);
std::shared_ptr<const EffectHandler> makePhasesHandler();
std::shared_ptr<const EffectHandler> makeExtraTurnHandler();
std::shared_ptr<const EffectHandler> makeProliferateHandler();
std::shared_ptr<const EffectHandler> makeTimeTravelHandler();
/// DICE-AND-COINS (effects/dice_handler.cpp): RollDice and FlipCoin announce their roll.
std::shared_ptr<const EffectHandler> makeDiceHandler();
std::shared_ptr<const EffectHandler> makeAmassHandler();
/// ASSIMILATE (effects/assimilate_handler.cpp): a graveyard creature card enters under the caster's control as a Borg.
std::shared_ptr<const EffectHandler> makeAssimilateHandler();
std::shared_ptr<const EffectHandler> makeEmpowerHandler();
std::shared_ptr<const EffectHandler> makeManifestHandler();
std::shared_ptr<const EffectHandler> makeIncubateHandler();
std::shared_ptr<const EffectHandler> makeProtectionHandler();
std::shared_ptr<const EffectHandler> makeAttachHandler();
// TOKEN-ATTACHED: `DB$ Token | AttachedTo$` links (defined in effects/attach_handler.cpp)
std::shared_ptr<const EffectHandler> makeTokenAttachedHandler();
std::shared_ptr<const EffectHandler> makePermanentEntersHandler();
/// KW-MUTATE: the merge of a mutating spell into its host (effects/permanent_handler.cpp); it undoes that merge.
std::shared_ptr<const EffectHandler> makeMutateMergeHandler();
std::shared_ptr<const EffectHandler> makeChooseHandler();
/// CHOSEN-STATE: ChooseCard of permanents; its family also undoes the chosen / imprinted cards kept on a permanent.
std::shared_ptr<const EffectHandler> makeChooseCardHandler();
std::shared_ptr<const EffectHandler> makeChooseSourceHandler();
/// CHOOSE-DIRECTION: ChooseDirection, picking left or right for a later link of the same resolve.
std::shared_ptr<const EffectHandler> makeChooseDirectionHandler();
/// CHOOSE-EVEN-ODD: ChooseEvenOdd, picking odd or even for a later link of the same resolve.
std::shared_ptr<const EffectHandler> makeChooseEvenOddHandler();
/// F3-3: how makeRememberEffect changes what a permanent remembers.
enum class RememberMode
{
    Append,
    Replace,
    Clear,
    /// Drops the named cards / players from the set instead of adding them (the Bookkeeping ForgetObjects$ link).
    Remove
};
/// F3-3: writes @p cards and @p players (player ids) into what @p source remembers between resolves, when the plan
/// runs and the source is still on the battlefield. Replace and Clear make the memory known; Append keeps it as
/// known or unknown as it was (appending to an unknown memory leaves it unknown). Remove drops the named objects
/// and keeps the known flag. Undo puts back the old cards, players and known flag (the ChooseCard family undoes it).
std::shared_ptr<PlannedEffect> makeRememberEffect(Server_Card *source,
                                                  const QList<Server_Card *> &cards,
                                                  const QList<int> &players,
                                                  RememberMode mode);
/// Moves @p card from @p owner's graveyard to exile when the plan runs and it is still there (undone by the zone
/// family). Defined in effects/zone_handler.cpp.
std::shared_ptr<PlannedEffect> makeGraveyardExileEffect(Server_Game *game, Server_Card *card, Server_Player *owner);
/// Keeps @p playerId on @p source as the player it chose (ChoosePlayer; read as `Player.Chosen`) when the plan runs
/// and the source is still on the battlefield. Undone by the ChooseCard family.
std::shared_ptr<PlannedEffect> makeChosenPlayerEffect(Server_Card *source, int playerId);
/// Announces a coin @p roller flipped with no call (@p face 1 heads, 2 tails) and notes it for Mode$ FlippedCoin.
/// Defined in effects/dice_handler.cpp.
std::shared_ptr<PlannedEffect> makeUncalledCoinFlipEffect(Server_Player *roller, int face);
/// CHOSEN-STATE: adds @p cards to the cards imprinted on @p source when the plan runs (undone by the ChooseCard
/// family). Remove drops them instead.
std::shared_ptr<PlannedEffect> makeImprintEffect(Server_Card *source,
                                                 const QList<Server_Card *> &cards,
                                                 bool skipUnmoved = false,
                                                 RememberMode mode = RememberMode::Append);
/// `Cleanup | ClearNamedCard$ True`: forgets the card name @p source chose, with its "Chosen:" annotation line, when
/// the plan runs (undone by the Choose family).
std::shared_ptr<PlannedEffect> makeClearNameEffect(Server_Card *source);
/// CHOSEN-STATE: drops @p cards from the cards chosen on @p source (the Bookkeeping ForgetObjects$ ChosenCard form);
/// undone by the ChooseCard family.
std::shared_ptr<PlannedEffect> makeForgetChosenEffect(Server_Card *source, const QList<Server_Card *> &cards);
/// CHANGEZONE-V4: shuffles @p player's library (library_search_handler.cpp). Its undo step is refused: the old order is
/// gone.
std::shared_ptr<PlannedEffect> makeShuffleEffect(Server_Player *player);
std::shared_ptr<const EffectHandler> makeLibraryLookHandler();
std::shared_ptr<const EffectHandler> makeDigUntilHandler();
std::shared_ptr<const EffectHandler> makeDiscoverHandler();
std::shared_ptr<const EffectHandler> makeCascadeHandler();
std::shared_ptr<const EffectHandler> makeRippleHandler();
std::shared_ptr<const EffectHandler> makeSetStateHandler();
std::shared_ptr<const EffectHandler> makeCounterPickHandler();
std::shared_ptr<const EffectHandler> makeCounterDefinedHandler();

/// True for a PutCounter / RemoveCounter link that the counter families plan as the plain NamedCounter forms (a put or
/// removal on a fixed or targeted permanent, a divided put, counters on tokens an earlier link makes) instead of an
/// effect of their own. The counter handlers take these links too; a guard and a replacement body, which can wrap or
/// run only the families' own effects, ask this to tell the two apart.
bool plainCounterForm(const rules::ScriptAbility &link);
/// The plain forms above: plans @p link into @p out.steps through the one counter plan (counter_defined_handler.cpp).
QString planPlainCounter(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out);
/// True for a RemoveCounter link the counter-pick family plans itself (counter_pick_handler.cpp).
bool counterPickForm(const rules::ScriptAbility &link);
std::shared_ptr<const EffectHandler> makeMultiplyCounterHandler();
std::shared_ptr<const EffectHandler> makeZoneHandler();
std::shared_ptr<const EffectHandler> makeAirbendHandler();
std::shared_ptr<const EffectHandler> makeZoneAllHandler();
std::shared_ptr<const EffectHandler> makeBalanceHandler();
std::shared_ptr<const EffectHandler> makeFixedTokensHandler();
/// Explore (CR 701.44, effects/explore_handler.cpp).
std::shared_ptr<const EffectHandler> makeExploreHandler();
std::shared_ptr<const EffectHandler> makeGainControlHandler();
/// ControlPlayer (CR 722): the caster controls the targeted player's next turn (effects/control_player_handler.cpp).
std::shared_ptr<const EffectHandler> makeControlPlayerHandler();
/// Called by Server_Game::sweepDurations when the turn has changed: gives back every permanent taken until end of turn
/// (see gain_control_handler.cpp).
void returnGainedControl(Server_Game &game);
std::shared_ptr<const EffectHandler> makeFightHandler();
std::shared_ptr<const EffectHandler> makeTargetOnlyHandler();
std::shared_ptr<const EffectHandler> makeEffectStaticHandler();
std::shared_ptr<const EffectHandler> makeDelayedTriggerHandler();
std::shared_ptr<const EffectHandler> makeRegenerateHandler();
std::shared_ptr<const EffectHandler> makePreventDamageHandler();
/// API-SMALL-1: Debuff (effects/debuff_handler.cpp), Fog (effects/fog_handler.cpp), Goad (effects/goad_handler.cpp).
std::shared_ptr<const EffectHandler> makeDebuffHandler();
/// ExchangePower (effects/debuff_handler.cpp): the source permanent and a target permanent swap powers.
std::shared_ptr<const EffectHandler> makeExchangePowerHandler();
std::shared_ptr<const EffectHandler> makeFogHandler();
std::shared_ptr<const EffectHandler> makeGoadHandler();
/// CHARM-CHOICE-TAIL (effects/charm_memory_handler.cpp): a Charm's `ChoiceRestriction$` ("choose one that hasn't been
/// chosen"). charmModeBarred: whether @p mode of @p charm may not be picked now; charmMemoryLink: the zero-effect link
/// that records the picks (with their undo) once the Charm's answer is in.
bool charmModeBarred(const Server_Card *source,
                     const Server_Game *game,
                     int casterId,
                     const rules::ScriptAbility &charm,
                     const QString &mode);
rules::ScriptAbility charmMemoryLink(const rules::ScriptAbility &charm, const QStringList &picked);
std::shared_ptr<const EffectHandler> makeCharmMemoryHandler();
std::shared_ptr<const EffectHandler> makeAlterAttributeHandler();
/// COMBAT-REQS: MustBlock (effects/must_block_handler.cpp).
std::shared_ptr<const EffectHandler> makeMustBlockHandler();
/// t5b-api-combat-small: BecomesBlocked, Block and SwitchBlock (effects/combat_block_handler.cpp).
std::shared_ptr<const EffectHandler> makeCombatBlockHandler();
/// API-SMALL-2: Learn, EachDamage and RemoveFromCombat (effects/learn_handler.cpp, each_damage_handler.cpp,
/// remove_from_combat_handler.cpp).
std::shared_ptr<const EffectHandler> makeLearnHandler();
std::shared_ptr<const EffectHandler> makeConniveHandler(); // API-SMALL-3
/// E5: Soulbond pairing (effects/soulbond_handler.cpp).
std::shared_ptr<const EffectHandler> makeSoulbondHandler();
std::shared_ptr<const EffectHandler> makeDetainHandler();        // API-SMALL-4
std::shared_ptr<const EffectHandler> makeEndureHandler();        // API-SMALL-3
std::shared_ptr<const EffectHandler> makeProtectionAllHandler(); // API-SMALL-3
std::shared_ptr<const EffectHandler> makeEachDamageHandler();
std::shared_ptr<const EffectHandler> makeRemoveFromCombatHandler();
std::shared_ptr<const EffectHandler> makeAnimateHandler();
std::shared_ptr<const EffectHandler> makeCopyHandler();
/// COPY-SPELL (effects/copy_spell_handler.cpp): CopySpellAbility.
std::shared_ptr<const EffectHandler> makeCopySpellHandler();
/// CHANGE-TARGETS (effects/change_targets_handler.cpp): ChangeTargets.
std::shared_ptr<const EffectHandler> makeChangeTargetsHandler();
/// CHANGE-TEXT (effects/change_text_handler.cpp): ChangeText colour word / basic land type swap, noted in the
/// annotation.
std::shared_ptr<const EffectHandler> makeChangeTextHandler();
/// EXCHANGE-TEXT-BOX (effects/exchange_text_box_handler.cpp): two creatures swap text boxes (Exchange of Words).
std::shared_ptr<const EffectHandler> makeExchangeTextBoxHandler();
std::shared_ptr<const EffectHandler> makeManaHandler();
/// ChangeX (effects/change_x_handler.cpp): rewrites the X of the spell a trigger is about.
std::shared_ptr<const EffectHandler> makeChangeXHandler();
std::shared_ptr<const EffectHandler> makeImmediateTriggerHandler();
/// OPT-ATTACK-COST (effects/attack_exert_handler.cpp): the synthetic AttackExert link of an OptionalAttackCost offer.
std::shared_ptr<const EffectHandler> makeAttackExertHandler();
/// KW-ENLIST (effects/attack_enlist_handler.cpp): the synthetic AttackEnlist link of an `OptionalAttackCost` offer
/// with `Cost$ Enlist`.
std::shared_ptr<const EffectHandler> makeAttackEnlistHandler();
/// KW-ENLIST: the creatures @p attacker's controller may tap for its enlist (untapped, nonattacking creatures without
/// summoning sickness, Haste aside), in battlefield order. Empty when there is none, so no offer is made.
QList<Server_Card *>
enlistCandidates(const rules::CardScriptLibrary &library, Server_Player *controller, const Server_Card *attacker);
std::shared_ptr<const EffectHandler> makePlayHandler();
/// DRAW (effects/draw_handler.cpp): Draw.
std::shared_ptr<const EffectHandler> makeDrawHandler();
/// A body's Draw link only the Draw handler can plan (it remembers the drawn cards, or skips the players who must not
/// draw); every other body Draw is planned by the resolver's chain draw.
bool drawNeedsHandlerInBody(const rules::ScriptAbility &link);
/// GAME-END (effects/game_end_handler.cpp): LosesGame, WinsGame, GameDrawn and Poison.
std::shared_ptr<const EffectHandler> makeGameEndHandler();
/// LIFE (effects/life_handler.cpp): SetLife, ExchangeLife and ExchangeLifeVariant (GainLife and LoseLife are chain
/// arms).
std::shared_ptr<const EffectHandler> makeLifeHandler();
/// The one player a single-target player effect (SetLife, Poison, LosesGame...) acts on: the target, or the Defined$
/// players. Returns the refusal when it has several arrows or a card target; @p affected is empty for nobody.
QString
singleTargetPlayers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QList<Server_Player *> &affected);

/// Synthetic immediate-trigger SVars for The Initiative and The Monarch (CR 725, CR 724,
/// effects/designation_handler.cpp).
inline const QString kInitiativeUpkeepSvar = QStringLiteral("__venture_undercity__");
inline const QString kInitiativeStealSvar = QStringLiteral("__take_initiative__");
inline const QString kMonarchStealSvar = QStringLiteral("__become_monarch__");
/// CY1: a cycling draw that a replacement body changes waits on the stack as this synthetic offer.
inline const QString kCyclingDrawSvar = QStringLiteral("__cycling_draw__");
/// CY2: the monarch's end-step draw, when a replacement body changes it, waits on the stack as this synthetic offer.
inline const QString kMonarchDrawSvar = QStringLiteral("__monarch_draw__");
/// Offers @p player's upkeep "venture into Undercity" trigger when they hold the initiative (CR 725.2).
Server_Card *offerInitiativeUpkeepVenture(Server_Game *game, Server_Player *player, GameEventStorage &ges);
/// Offers @p attacker's "you take the initiative" trigger after dealing combat damage to the holder (CR 725.2).
Server_Card *offerInitiativeCombatSteal(Server_Game *game, Server_Player *attacker, GameEventStorage &ges);
/// Offers @p attacker's "you become the monarch" trigger after dealing combat damage to the monarch (CR 724.2).
Server_Card *offerMonarchCombatSteal(Server_Game *game, Server_Player *attacker, GameEventStorage &ges);
/// CY2: offers the monarch's end-step "draw a card" (CR 726.2) as a stack item; resolving it draws through the draw
/// replacements, bodies included. Null when there is no stack to hold it.
Server_Card *offerMonarchEndStepDraw(Server_Game *game, Server_Player *monarch, GameEventStorage &ges);
/// CR 704.5t: removes a dungeon in @p caster's command zone when its bottom room trigger is no longer on the stack.
void completeDungeonIfDone(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           Server_Player *caster,
                           const QString &tokenScript,
                           GameEventStorage &ges,
                           QList<ResolveUndoStep> &undoSteps);

/// B7: puts counters of @p counterType on @p card on @p table (@p controller's battlefield) and drops the active
/// evaluation cache. The one place counters are put by an effect: @p delta is the amount before the counter
/// replacements (CR 614.1, 122.6: Hardened Scales, Doubling Season, a Solemnity stop), which this applies itself
/// through effectsupport::replacedCounterCount, so a caller passes what the effect says. @p amountReplaced: the caller
/// fixed the amount earlier (a planned amount that is shown, remembered or divided before the put), so they are not
/// applied again. Every put, that one too, is judged against the board as it is now, with who puts it and with what
/// (@p cause): when effectsupport::counterBlocker finds a line about these counters it can't apply, it puts nothing,
/// records a gap and tells the players what to put by hand. @p asItEnters: the lines of permanents entering together
/// with it don't apply yet (CR 614.12); false for a permanent that is already there. @p byGameRule: a rule of the game
/// puts them, not an effect (CounterPlacement::byGameRule). Returns how many were put (0 for @p delta <= 0, a counter
/// that can't be put, a replacement that left none, or a put left to the players). A change is recorded as one
/// CardCounter step in @p undoSteps when given.
int addCounters(GameEventStorage &ges,
                Server_Player *controller,
                Server_CardZone *table,
                Server_Card *card,
                const QString &counterType,
                int delta,
                const CounterCause &cause,
                QList<ResolveUndoStep> *undoSteps = nullptr,
                bool asItEnters = true,
                bool byGameRule = false,
                bool amountReplaced = false);

/// addCounters() for the counter @p counterId @p card already has, for a counter with no name or a second one of a
/// name: the same gate and replacements, put by its id. Returns how many landed.
int addCountersById(GameEventStorage &ges,
                    Server_Player *controller,
                    Server_Card *card,
                    int counterId,
                    int delta,
                    const CounterCause &cause);

/// B7: takes @p amount counters of @p counterType off @p card, which is in @p zone (held by @p controller), the
/// mirror of addCounters. At most what the card holds comes off; returns how many did (0 for @p amount <= 0, a kind
/// the card has no id for, or none held). It is the one place a counter comes off by an effect, a cost or a rule of the
/// game: it drops the active evaluation cache and raises the CounterRemoved / CounterRemovedOnce triggers (the last
/// time counter of suspend and vanishing, CR 702.62 / 702.63) through mutators::setCardCounter, unless @p raiseTrigger
/// is false (a copy, a state-based annihilation). A change is recorded as one CardCounter step in @p undoSteps when
/// given; a caller with an undo record of its own passes none.
int removeCounters(GameEventStorage &ges,
                   Server_AbstractPlayer *controller,
                   Server_CardZone *zone,
                   Server_Card *card,
                   const QString &counterType,
                   int amount,
                   QList<ResolveUndoStep> *undoSteps = nullptr,
                   bool raiseTrigger = true);

/// The same for the counter with id @p counterId, whatever it is named: a manual counter with no name and a counter a
/// client named under an id of its own come off like any other. Every name-form call ends here.
int removeCounters(GameEventStorage &ges,
                   Server_AbstractPlayer *controller,
                   Server_CardZone *zone,
                   Server_Card *card,
                   int counterId,
                   int amount,
                   QList<ResolveUndoStep> *undoSteps = nullptr,
                   bool raiseTrigger = true);

/// Why the late-bound token fight of a RepeatEach pass (`Defined$ Imprinted & Remembered`) cannot be resolved, or an
/// empty string. Reads the board, checking only the statics that can reach the fighter or @p tokenFacts, and never
/// asks a question, so the RepeatEach splice can run it before its ChooseOrder prompt.
QString tokenFightRefusal(const EffectPlanContext &ctx,
                          const rules::ScriptAbility &link,
                          Server_Card *fighter,
                          Server_Player *fighterController,
                          const rules::CardFacts &tokenFacts,
                          int tokenCount,
                          bool tokenHasCounters);

/// Aftermath of the token-fight loop whose passes made @p tokenGroups: once every token exists and every fight has run,
/// tokens lethally damaged in the fights are destroyed (they are not state-based actions until the whole spell is
/// done).
std::shared_ptr<PlannedEffect> makeTokenFightAftermathEffect(Server_Game *game,
                                                             const rules::CardScriptLibrary &library,
                                                             const QList<int> &tokenGroups);
} // namespace effecthandlers

#endif
