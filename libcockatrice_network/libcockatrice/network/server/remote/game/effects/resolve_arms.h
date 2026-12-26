#ifndef SERVER_RESOLVE_ARMS_H
#define SERVER_RESOLVE_ARMS_H

// RESOLVER-SPLIT: the pieces of CardEffectResolver::resolve() that the Pump/PumpAll and Discard/Sacrifice arms share
// with it. The plan arms are the resolver's own code moved out as is; they are free functions over references to the
// resolver's locals, not registered EffectHandlers.

#include "../effect_handler.h"
#include "../server_card_effects.h"
#include "guarded_effect.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

class Event_GameLogNotice;

namespace resolvearms
{

/// F2-5: where a discarded card goes when its owner chose between replacement lines (hand cards only).
struct DiscardRedirect
{
    QString zone;         ///< the owner's zone (`ZoneNames`): exile, or the hand (the card stays)
    bool madness = false; ///< exiled by madness: the owner is asked whether to cast it
    bool reveal = false;  ///< the replacement reveals the card (library top only)
};

struct Step
{
    enum Kind
    {
        Draw,
        Life,
        LeaveBattlefield,
        Mill,
        Designation,
        Damage,
        CardCounter,
        NamedCounter,
        PlayerCounter, ///< a counter on `players` (poison), the player counterpart of NamedCounter
        CreateTokens,
        Discard,
        Pump,
        Counter,
        Handler,
        Regenerate, ///< a regeneration shield replaces the destruction of `card` on `controller`'s battlefield
        Prevent,    ///< prevention shields on `card` (on `controller`'s battlefield) stop `amount` damage (REPL-S4)
        Umbra,      ///< an Aura with Umbra armor replaces the destruction of `card` (its damage is removed and
                    ///< `umbraAura` is destroyed); not regeneration, so nothing taps (CR 702.89a)
    } kind;
    QList<Server_Player *> players = {};
    int amount = 0;
    /// Damage, CardCounter: the permanent (Counter: the spell on the stack of `controller`), whose battlefield it is
    /// on, and (CardCounter) which counter
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr;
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
    /// Designation: a Command_SetDesignation::Designation value
    int designation = 0;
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

/// What the resolver does after a plan arm: carry on with the next link, return the arm's string, or leave the link
/// loop.
enum class ArmOutcome
{
    Continue,
    Return,
    Break
};

/// References to the resolver's locals that the plan arms read and change.
struct PlanArmContext
{
    const rules::CardScriptLibrary &library;
    Server_Card *card;
    Server_Player *caster;
    Server_Card *sourcePermanent;
    const QList<Server_Player *> &players;
    const EffectPlanContext &handlerContext;
    const Target &target;
    const QList<Target> &allTargets;
    const std::function<QList<Server_Player *>(const QString &)> &definedPlayers;
    const std::function<bool(const PromptSpec &, QStringList &)> &ask;
    const std::function<QString(Server_Card *, Server_Player *, Step &)> &leave;
    PromptCursor &prompts;
    RememberedCards &remembered;
    const QHash<const Server_Player *, QList<Server_Card *>> &plannedDrawn;
    const int &tokensPlanned;
    const QList<rules::CardFacts> &plannedTokenFacts;
    QList<Step> &steps;
    int &supportedEffects;
    QStringList &skippedWarnings;
    QSet<const Server_Card *>
        dyingExile{}; ///< DAMAGE-PARAMS: creatures planDyingExile marked (not in the aggregate init)
};

/// KW-EXPLOIT (effects/discard_sacrifice_arm.cpp): notes that @p exploiter is about to exploit @p sacrificed, both
/// still on the battlefield.
void noteExploited(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   Server_Card *sacrificed,
                   int controllerId,
                   Server_Card *exploiter);
/// DAMAGE-PARAMS (effects/deal_damage_arm.cpp): reads `ReplaceDyingDefined$` of a DealDamage / DamageAll link after its
/// damage is planned and plans the "exile instead of dying this turn" marks. Returns the refusal, or empty.
QString planDyingExile(PlanArmContext &arm, const rules::ScriptAbility &link);
/// DR2g (effects/deal_damage_arm.cpp): `RememberDamaged$ True` on a DealDamage / DamageAll link appends the permanents
/// the link damaged (@p damaged, in damage order) and the players it damaged (@p damagedPlayers) to the chain's
/// Remembered list.
void rememberDamaged(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     const QList<Server_Card *> &damaged,
                     const QList<Server_Player *> &damagedPlayers);
/// DealDamage `Defined$ TriggeredTarget` (effects/deal_damage_arm.cpp): true when the damage that set the trigger off
/// hit a permanent. @p out then holds it, or no card when it has since left the battlefield (nothing is dealt).
bool triggeredTargetPermanent(const PlanArmContext &arm, const QString &defined, Target &out);
/// DealDamage's other card-valued `Defined$` forms (Self, Enchanted, Equipped, Remembered, TriggeredCard,
/// TriggeredAttacker; effects/deal_damage_arm.cpp). False when @p defined is not one of these (the caller falls back
/// to damagePlayers); true with @p reason set is a refusal, true with @p reason empty hands back the cards to damage
/// in @p out (possibly none, e.g. an empty Remembered).
bool resolveDamageDefinedCards(const PlanArmContext &arm,
                               const QString &defined,
                               QList<EffectTarget> &out,
                               QString &reason);
/// The lethal-damage pass's leave(): a creature marked by planDyingExile goes to exile (its own step) instead of @p
/// step's zone.
QString leaveOrExile(PlanArmContext &arm, Server_Card *creature, Server_Player *battlefield, Step &step);

/// Discard and Sacrifice links (effects/discard_sacrifice_arm.cpp). The returned string is the refusal when @p outcome
/// is Return.
QString planDiscardSacrificeArm(PlanArmContext &arm,
                                const rules::ScriptAbility &link,
                                const QString &api,
                                const QString &defined,
                                bool targeted,
                                ArmOutcome &outcome);

/// Runs a LeaveBattlefield @p step: the permanents leave together, sacrificed ones are noted as such, and the undo
/// record (with a notice when a replacement sends them elsewhere) is appended. @p dealtTo: the damage this resolve
/// marked on a permanent, which undo leaves out. @p forget, when set, returns true for a permanent undo must not bring
/// back. A card no longer on the battlefield is skipped, with a CARD_PARTIALLY_RESOLVED notice in @p notices and a
/// gap record, both under @p cardName (the resolving card).
void runLeaveStep(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  const Step &step,
                  const QString &cardName,
                  const std::function<int(Server_Card *)> &dealtTo,
                  GameEventStorage &ges,
                  QList<ResolveUndoStep> &undoSteps,
                  QList<Event_GameLogNotice> &notices,
                  const std::function<bool(int controllerId, int cardId)> &forget = {});

/// The Step::Discard execute case, the ResolveUndoStep::Discard check and undo cases.
void executeDiscardStep(Server_Game *game,
                        const Step &step,
                        GameEventStorage &ges,
                        QList<ResolveUndoStep> &recordSteps);
QString checkDiscardUndo(Server_Game *game, const ResolveUndoStep &step);
void undoDiscardStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

/// Pump and PumpAll links (effects/pump_arm.cpp).
QString planPumpArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QString &api,
                    bool targeted,
                    ArmOutcome &outcome);
/// The Step::Pump execute case and the ResolveUndoStep::EotBuff undo case.
void executePumpStep(Server_Game *game, const Step &step, QList<ResolveUndoStep> &recordSteps, GameEventStorage &ges);
void undoPumpStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

} // namespace resolvearms

#endif
