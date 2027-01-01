#ifndef SERVER_RESOLVE_STEP_H
#define SERVER_RESOLVE_STEP_H

// One planned step of a resolve (the unit the resolver executes, guards, undoes) and the target an arrow points at.
// Split out of resolve_arms.h so an EffectPlan (effect_handler.h) can carry steps: a handler may plan the shared step
// kinds, and the resolver gives them the link's guard and late amount, as it does for the built-in steps.

#include "../remembered_object.h"
#include "../server_card_effects.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <functional>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

class GameEventStorage;
class PlannedEffect;
class Server_Card;
class Server_Player;

namespace guardedeffect
{
enum class Verdict;
/// Reads a link's condition against the live board. Built at planning, called when the step runs.
using Reader = std::function<Verdict(GameEventStorage &ges)>;
/// Reads an amount when a step runs: false when it can't be read.
using AmountReader = std::function<bool(GameEventStorage &ges, int &out)>;
} // namespace guardedeffect

namespace resolvearms
{

/// F2-5: where a discarded card goes when its owner chose between replacement lines (hand cards only).
struct DiscardRedirect
{
    QString zone;         ///< the owner's zone (`ZoneNames`): exile, or the hand (the card stays)
    bool madness = false; ///< exiled by madness: the owner is asked whether to cast it
    bool reveal = false;  ///< the replacement reveals the card (library top only)
};

class StepOp;

struct Step
{
    const StepOp *op = nullptr; ///< what the step does (`stepkind`)
    QList<Server_Player *> players = {};
    int amount = 0;
    /// Damage, CardCounter: the permanent (Counter: the spell on the stack of `controller`), whose battlefield it is
    /// on, and (CardCounter) which counter
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr;
    /// Damage, CardCounter, NamedCounter: `card` as it was on the battlefield before the first step ran
    /// (EffectPlanContext::plannedPermanent). An earlier step may change its controller, so the step reads whose
    /// battlefield it is on from this.
    RememberedObject subject = {};
    int counterId = 0;
    /// Prevent: the card dealing the damage, for a shield tied to one chosen source (null: unknown)
    const Server_Card *source = nullptr;
    /// Prevent: the damage can't be prevented, so only a redirecting shield (Reflect Damage) takes any of it
    bool unpreventable = false;
    /// Damage, Life: who the DamageDone event names when a link's DamageSource$ isn't the resolve's own (null: it is)
    Server_Card *dealtBy = nullptr;
    int dealtByController = -1;
    /// Umbra: the Aura with Umbra armor attached to `card`, which is destroyed instead of it.
    Server_Card *umbraAura = nullptr;
    /// Umbra: `umbraAura` is sacrificed instead and `card` gains indestructible until end of turn (no damage heal).
    bool umbraSacrifice = false;
    /// Discard: the chosen cards in players.first()'s hand
    QList<Server_Card *> discarded = {};
    /// Discard: who controls the spell or ability that made them discard (ValidCause$); -1 unknown.
    int causeControllerId = -1;
    /// Discard: F2-5: the owner's answer for a card two replacement lines treat differently, by card id
    QMap<int, DiscardRedirect> discardRedirects = {};
    /// Discard: the resolve pauses after this step, so the question for a madness card waits until it has finished
    bool holdMadness = false;
    /// NamedCounter: the counter's name (Forge's or ours) and, in amount, the signed change to make
    QString counterType = {};
    /// LeaveBattlefield: cards keyed by (battlefield they are on, owner whose zone they go to)
    QMap<std::pair<Server_Player *, Server_Player *>, QList<Server_Card *>> cards = {};
    /// LeaveBattlefield for lethal damage: the creatures in `cards` as they were on the battlefield before the first
    /// step ran (EffectPlanContext::plannedPermanent), so followDyingPermanents finds them again.
    QList<RememberedObject> dying = {};
    /// LeaveBattlefield: the owner's zone the cards go to, and where in it (-1 is the bottom)
    QString destination = ZoneNames::GRAVE;
    int x = 0;
    /// LeaveBattlefield: the cards are shuffled into `destination` after the move (undo then refuses)
    bool shuffle = false;
    /// LeaveBattlefield: the cards are sacrificed (noted for Mode$ Sacrificed triggers and TurnHistory::sacrifices)
    bool sacrificed = false;
    /// LeaveBattlefield: the cards are destroyed (a Destroy effect or lethal damage), for Mode$ Destroyed (#2269)
    bool destroyed = false;
    /// LeaveBattlefield: the player who controls the spell or ability destroying them (-1 unknown), for ValidCauser$
    int causerId = -1;
    /// LeaveBattlefield: the permanent whose exploit ability this sacrifice is (Mode$ Exploited); null otherwise
    Server_Card *exploiter = nullptr;
    /// LeaveBattlefield: the permanent whose graveyard redirect sent these cards to `destination` (one notice per step)
    const Server_Card *redirector = nullptr;
    /** CreateTokens: token script names and how many of each, and whether they enter tapped */
    QList<std::pair<QString, int>> tokens = {};
    bool tapped = false;
    /// CreateTokens: TOKEN-ATEOT: what happens to the tokens at the beginning of the next end step (a
    /// rules::TokenEffect::EndStep value, 0 for nothing).
    int endStepAction = 0;
    /// CreateTokens: AtEOTCondition$ (a rules::TokenEffect::EndStepCondition value, 0 for none) of that duty.
    int endStepCondition = 0;
    /// CreateTokens: EXPR-COUNT-2: `TokenPower$`/`TokenToughness$` worked out at plan time ("3/3"); empty keeps the
    /// script's P/T.
    QString tokenPt;
    /// CreateTokens: TOKEN-COUNTERS: the counters each new token enters with (`WithCountersType$`/`Amount$`); empty
    /// means none. They are put on within this step, so undo removes them with the tokens.
    QString tokenCounterType;
    int tokenCounterAmount = 0;
    /// CreateTokens / NamedCounter / Pump: TOKEN-ATEOT & PumpAll: a CreateTokens step files the tokens it made under
    /// `tokenGroup`; a NamedCounter or Pump step with the same id (no card) puts its counters or template buff on each
    /// matching token (if `tokenScripts` is non-empty, only tokens whose script is in `tokenScripts`).
    int tokenGroup = -1;
    /// NamedCounter: PLACER: the player the counters are put by (`Placer$`), so a "whenever a player puts counters"
    /// trigger and the turn history see that player; -1 keeps the resolving controller.
    int placerId = -1;
    /// NamedCounter: RemovePhase$ End of Turn: a rules::TokenEffect::EndStep value (0 for none). The counters this step
    /// really puts on `card` come off again at the next end step, by an end-step duty.
    int removeAction = 0;
    /// IMPRINT-TOKENS: the tokens this CreateTokens step makes are imprinted on the resolving source permanent, where
    /// a later link of the resolve reads them as `Defined$ Imprinted` (`ImprintTokens$ True`).
    bool imprintOnSource = false;
    /// TOKEN-REMEMBER-SOURCE: the tokens this CreateTokens step makes remember the resolving source permanent
    /// (`RememberSource$ True`), so their own static reads that card as `Remembered`.
    bool rememberSourceOnTokens = false;
    /// `TokenRemembered$ ExiledCards`: the cards the cost exiled earlier in the resolve; each token this CreateTokens
    /// step makes remembers them (undone with the tokens).
    QList<Server_Card *> rememberExiledOnTokens;
    /// CreateTokens: the creature type / colour the source chose, read at plan time (empty: the script's own).
    QString tokenChosenType;
    QString tokenChosenColor;
    /// CreateTokens: AddTriggersFrom: {card name, "#T<n>"} of the triggered abilities each token is made with.
    QList<QPair<QString, QString>> tokenGainedTriggers = {};
    QSet<QString> tokenScripts = {};
    /// CreateTokens: TOKEN-ATTACKING: the tokens join the combat attacking this player (and planeswalker/battle, or -1)
    bool attackIn = false;
    int attackPlayerId = -1;
    int attackCardId = -1;
    /// CreateTokens: TOKEN-BLOCKING: the tokens join the combat blocking this attacker (`TokenBlocking$`)
    bool blockIn = false;
    int blockAttackerPlayerId = -1;
    int blockAttackerCardId = -1;
    /// Pump: the until-end-of-turn buffs to add
    QList<EndOfTurnBuff> buffs = {};
    /// Pump: (player id, card id) of the permanents marked to skip their controller's next untap step (PUMP-HIDDEN-KW)
    QList<std::pair<int, int>> noUntap = {};
    /// Pump: the permanents that `buffs` and `noUntap` name by (player id, card id), as they were on the battlefield
    /// before the first step ran (EffectPlanContext::plannedPermanent). An earlier step may change their controller, so
    /// followPumpedPermanents finds them again when the step runs.
    QMap<std::pair<int, int>, RememberedObject> pumped = {};
    /// Handler: an effect planned by a registered EffectHandler
    std::shared_ptr<PlannedEffect> effect = {};
    /// LeaveBattlefield: the follow-up links of a Moved replacement, run after the move with their own undo
    QList<std::shared_ptr<PlannedEffect>> followUps = {};
    /// Damage, CardCounter (loyalty), Life: the step is damage dealt by a DealDamage / DamageAll link, so
    /// DamageDone triggers watch it
    bool dealsDamage = false;
    /// Life: a loss a replacement effect makes (a draw replacement that costs life), not the resolving spell or
    /// ability, so it has no ValidCause$ controller.
    bool noLossCause = false;
    /// NamedCounter / PlayerCounter: the damage the counter change stands for, for DamageDone triggers (the
    /// counter count can differ from it through the counter replacement lines).
    int damageAmount = 0;
    /// F1-5: the step's condition, read when the step is reached. Skip does nothing and adds no undo entry; Unreadable
    /// does nothing and is reported as a partial resolve (guardLabel names the part).
    guardedeffect::Reader guard = {};
    QString guardLabel = {};
    /// F1-5: an amount that reads what an earlier link changes is worked out when the step is reached (false: it can't
    /// be read now, the step is reported like an unreadable guard). The signed change, as `amount` is.
    guardedeffect::AmountReader lateAmount = {};
    /// Life: the amount is the damage the resolving spell has dealt so far (a later link's
    /// `Count$TotalDamageDoneByThisTurn`; the damage tally is only written after the whole resolve). 1 gains that
    /// much, -1 loses it, 0 when the step reads something else.
    int amountIsDamageDealt = 0;
    /// Draw: the drawn cards are revealed to everyone (`Reveal$ True/All`).
    bool reveal = false;
};

/// The one target an arrow from the spell points at.
struct Target
{
    Server_Player *player = nullptr;
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr; ///< whose battlefield (or other zone, see zone) the card is in
    QString zone;                        ///< the card's zone; the battlefield unless the link's handler allows more
};

} // namespace resolvearms

/// The step kinds; step_effects.cpp says what each does.
namespace stepkind
{
extern const resolvearms::StepOp *const Draw;
extern const resolvearms::StepOp *const Life;
extern const resolvearms::StepOp *const LeaveBattlefield;
extern const resolvearms::StepOp *const Mill;
extern const resolvearms::StepOp *const Damage;
extern const resolvearms::StepOp *const CardCounter;
extern const resolvearms::StepOp *const NamedCounter;
extern const resolvearms::StepOp *const
    PlayerCounter; ///< a counter on `players` (poison), the player counterpart of NamedCounter
extern const resolvearms::StepOp *const CreateTokens;
extern const resolvearms::StepOp *const Discard;
extern const resolvearms::StepOp *const Pump;
extern const resolvearms::StepOp *const Counter;
extern const resolvearms::StepOp *const Handler;
extern const resolvearms::StepOp *const Regenerate;
extern const resolvearms::StepOp *const Prevent;
extern const resolvearms::StepOp *const Umbra;
} // namespace stepkind

#endif
