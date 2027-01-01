#ifndef SERVER_RESOLVE_ARMS_H
#define SERVER_RESOLVE_ARMS_H

// RESOLVER-SPLIT: the pieces of CardEffectResolver::resolve() that the Pump/PumpAll and Discard/Sacrifice arms share
// with it. The plan arms are the resolver's own code moved out as is; they are free functions over references to the
// resolver's locals, not registered EffectHandlers.

#include "../effect_handler.h"
#include "../resolve_pause.h"
#include "../server_card_effects.h"
#include "guarded_effect.h"
#include "resolve_step.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <optional>

class Event_GameLogNotice;
class LibraryLedger;

namespace damageplanner
{
class DamagePlanner;
}
namespace effecthandlers
{
struct ChainLibraryUse;
}

namespace leaveplanner
{
class LeavePlanner;
}

namespace resolvearms
{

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
/// DAMAGE-PARAMS (effects/deal_damage_handler.cpp): reads `ReplaceDyingDefined$` of a DealDamage / DamageAll link after
/// its damage is planned and plans the "exile instead of dying this turn" marks. Returns the refusal, or empty.
QString planDyingExile(PlanArmContext &arm, const rules::ScriptAbility &link);
/// DAMAGE-SOURCE input: the resolver's per-link state the source choice reads.
struct DamageSourceInput
{
    Server_Card *defaultSource; ///< the ability's own source
    int defaultController;      ///< its controller's player id
    bool targeted;              ///< the link has its own targets
    const QList<Target> &parentTargets;
    bool skippedBefore; ///< an earlier targeted link was skipped
    const QSet<const Server_Card *> &leaving;
};
/// DAMAGE-SOURCE result: who deals the damage and how it is named.
struct DamageSourcePlan
{
    Server_Card *source = nullptr;
    int controllerId = -1;
    bool eventSourceNamed = false;
    bool skipLink = false; ///< the named source is gone: the link deals nothing (supportedEffects already counted)
    const Server_Card *namedSource = nullptr;
    const rules::CardFacts *namedLastKnown = nullptr;
    bool namedSourceMine = true;
};
/// DAMAGE-SOURCE (effects/deal_damage_handler.cpp): reads `DamageSource$` of a DealDamage / DamageAll link. Returns
/// the refusal, or empty.
QString planDamageSource(PlanArmContext &arm,
                         const DamageSourceInput &in,
                         const rules::ScriptAbility &link,
                         DamageSourcePlan &plan);
/// DR2g (effects/deal_damage_handler.cpp): `RememberDamaged$ True` on a DealDamage / DamageAll link appends the
/// permanents the link damaged (@p damaged, in damage order) and the players it damaged (@p damagedPlayers) to the
/// chain's Remembered list.
void rememberDamaged(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     const QList<Server_Card *> &damaged,
                     const QList<Server_Player *> &damagedPlayers);
/// DealDamage `Defined$ TriggeredTarget` (effects/deal_damage_handler.cpp): true when the damage that set the trigger
/// off hit a permanent. @p out then holds it, or no card when it has since left the battlefield (nothing is dealt).
bool triggeredTargetPermanent(const PlanArmContext &arm, const QString &defined, Target &out);
/// DealDamage's other card-valued `Defined$` forms (Self, Enchanted, Equipped, Remembered, TriggeredCard,
/// TriggeredAttacker; effects/deal_damage_handler.cpp). False when @p defined is not one of these (the caller falls
/// back to damagePlayers); true with @p reason set is a refusal, true with @p reason empty hands back the cards to
/// damage in @p out (possibly none, e.g. an empty Remembered).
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
/// Keys the creatures of a lethal damage step (Step::dying) by the battlefield they are on now: an earlier step may
/// have changed their controller. Their owners stay.
void followDyingPermanents(Step &step);

/// The stepkind::Discard execute case, the ResolveUndoStep::Discard check and undo cases.
void executeDiscardStep(Server_Game *game,
                        const Step &step,
                        GameEventStorage &ges,
                        QList<ResolveUndoStep> &recordSteps);
QString checkDiscardUndo(Server_Game *game, const ResolveUndoStep &step);
void undoDiscardStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

/// What replaces the destruction of a permanent, as the resolver's destructionSave reads it (CR 702.89a, 122.1c).
struct DestroySave
{
    enum Kind
    {
        None,
        Regenerate,
        Umbra,
        Shield,
        Ambiguous,
        Survives,
        Unknown
    } kind = None;
    Server_Card *umbra = nullptr;
    bool sacrifice = false;
    QString reason;
};
/// What the Destroy and DestroyAll arms take from the resolver: the leave planner and its leaving set, and the helpers
/// the lethal-damage pass shares (destruction save, indestructible, the shield step, and leaving with a question).
struct DestroyDeps
{
    leaveplanner::LeavePlanner &leavePlanner;
    QSet<const Server_Card *> &leaving;
    std::function<bool()> halted;
    std::function<DestroySave(Server_Player *, Server_Card *, bool)> save;
    std::function<bool(const Server_Card *)> indestructible;
    std::function<Step(Server_Card *, Server_Player *)> shield;
    std::function<QString(Server_Card *, Server_Player *, Step &)> leaveAsking;
};
/// DestroyAll and Destroy links (effects/destroy_handler.cpp). Return the refusal, or empty; with deps.halted() set an
/// empty return means a question is waiting.
QString
planDestroyAllArm(PlanArmContext &arm, const rules::ScriptAbility &link, bool targeted, const DestroyDeps &deps);
QString planDestroyArm(PlanArmContext &arm,
                       const rules::ScriptAbility &link,
                       const QString &api,
                       const QString &defined,
                       bool targeted,
                       const DestroyDeps &deps);

/// GainLife and LoseLife links (effects/life_handler.cpp), the stepkind::Life execute case, and the
/// ResolveUndoStep::Life check and undo cases. @p noteDamage hears a damage step's life loss (step, victim, amount).
QString planLifeArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QString &api,
                    const QString &defined,
                    bool targeted,
                    const QList<rules::ScriptAbility> &supportedLinks,
                    int linkIndex,
                    ArmOutcome &outcome);
void executeLifeStep(Server_Game *game,
                     const Step &step,
                     Server_Player *caster,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &recordSteps,
                     const std::function<void(const Step &, Server_Player *, int)> &noteDamage);
QString checkLifeUndo(Server_Game *game, const ResolveUndoStep &step);
void undoLifeStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

/// What the DealDamage / DamageAll arm takes from the resolver beyond PlanArmContext.
struct DealDamageDeps
{
    damageplanner::DamagePlanner &damage;
    EffectPlanContext &handlerContext; ///< ExcessSVar$ is set on it
    Server_Game *game;
    const QList<rules::ScriptAbility> &supportedLinks;
    int linkIndex;
    const QHash<int, std::pair<int, int>> &repeatPass;
    const QHash<int, QList<Server_Player *>> &repeatPassPlayers;
    const effecthandlers::ChainLibraryUse &chainUse;
    const LibraryLedger &libraryLedger;
    const QList<Target> &parentTargets;
    const QList<bool> &skippedTargetedBefore;
    const QSet<const Server_Card *> &leaving;
    bool planPreventionStopped; ///< an earlier link said damage can't be prevented this turn
    std::function<bool()> halted;
};
/// DealDamage and DamageAll links (effects/deal_damage_handler.cpp). Nothing when the link is planned (and counted)
/// or, with @p skipLink, does nothing more; a value is what the resolver returns, empty when a question is pending.
std::optional<QString> planDealDamageArm(PlanArmContext &arm,
                                         const rules::ScriptAbility &link,
                                         const QString &api,
                                         const QString &defined,
                                         bool targeted,
                                         const DealDamageDeps &deps,
                                         bool &skipLink);

/// PutCounter, RemoveCounter and PutCounterAll (effects/counter_defined_handler.cpp). Nothing when the link is planned
/// (the caller counts it, @p steps holds its steps); a value is the refusal the resolver returns, empty when a question
/// is pending.
std::optional<QString> planCounterArm(const rules::ScriptAbility &link,
                                      const QString &api,
                                      const EffectPlanContext &handlerContext,
                                      QList<Step> &steps);

/// Pump and PumpAll links (effects/pump_arm.cpp).
QString planPumpArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QString &api,
                    bool targeted,
                    ArmOutcome &outcome);
/// Points the buffs and untap marks of a Pump step at the battlefields its recorded permanents (Step::pumped) are on
/// now, and drops those of a permanent that left the battlefield (CR 400.7). Players, perpetual buffs of a card that is
/// elsewhere and permanents that were not recorded stay as planned.
void followPumpedPermanents(Step &step);
/// The stepkind::Pump execute case and the ResolveUndoStep::EotBuff undo case.
void executePumpStep(Server_Game *game, const Step &step, QList<ResolveUndoStep> &recordSteps, GameEventStorage &ges);
void undoPumpStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

/// How the resolver words the notice for cards a graveyard redirect sent elsewhere.
using RedirectNoticeFn = std::function<
    Event_GameLogNotice(const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &)>;

/// The stepkind::Counter execute case, the ResolveUndoStep::CounterSpell check and undo cases
/// (effects/counter_spell_handler.cpp). undoCounterSpellStep returns the spell it put back on the stack (null when
/// none), for the caller to restore arrows.
/// Plans a Counter link on a spell or ability on a stack. @p skipLink: the link is done and does nothing more.
QString planCounterSpellArm(PlanArmContext &arm,
                            const rules::ScriptAbility &link,
                            const QString &api,
                            const QString &defined,
                            bool targeted,
                            bool &skipLink);
void executeCounterStep(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Step &step,
                        Server_Player *caster,
                        GameEventStorage &ges,
                        QList<ResolveUndoStep> &undoSteps,
                        QList<Event_GameLogNotice> &notices,
                        const RedirectNoticeFn &makeRedirectNotice);
QString checkCounterSpellUndo(Server_Game *game, const QList<ResolveUndoStep> &recordSteps, int stepIndex);
Server_Card *undoCounterSpellStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

/// The stepkind::Mill execute case, and the ResolveUndoStep::Mill and MillExile check and undo cases
/// (effects/mill_handler.cpp). milledZone is where a Mill or MillExile step's cards are; milledCardRef is where the
/// milled card @p id sits in @p holder as a move addresses it (its id, or its position in a library; -1 gone).
/// The resolver's bookkeeping a Mill plan reads and writes, beyond PlanArmContext.
struct MillDeps
{
    QHash<const Server_Player *, int> &milledSoFar;          ///< cards earlier links take off each library
    const QString &handChangedBy;                            ///< the earlier effect that changes a hand; empty: none
    std::function<void(const Server_Player *)> milledToHand; ///< a redirect puts a milled card into this hand
};
QString planMillArm(PlanArmContext &arm,
                    const rules::ScriptAbility &link,
                    const QList<rules::ScriptAbility> &supportedLinks,
                    int linkIndex,
                    const MillDeps &deps);
QString milledZone(const ResolveUndoStep &step);
int milledCardRef(const Server_CardZone *holder, int id);
void executeMillStep(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const QList<Server_Player *> &players,
                     const Step &step,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &record,
                     QList<Event_GameLogNotice> &notices,
                     QHash<const Server_Card *, resolvepause::SavedCardRef> &stepRemaps,
                     const RedirectNoticeFn &redirectNotice);
QString checkMillUndo(Server_Game *game, const ResolveUndoStep &step);
void undoMillStep(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges);

struct TokenArmState; // resolve_internal.h

/// The built-in link an arm handler is asked to plan (EffectPlanContext::arm): the resolver's facts about it, what the
/// arm takes beyond PlanArmContext, and what the resolver does next.
struct ArmLink
{
    PlanArmContext &context;
    Server_Game *game;
    const QString &api;
    const QString &defined;
    bool targeted;
    bool countsTargetedPlayers;
    bool tokenOwnerReadsTarget; ///< only worked out for a Token link
    int linkIndex;
    int startLinkIndex;
    int stepsBeforeLink;
    const QList<rules::ScriptAbility> &supportedLinks;
    const QMap<QString, QString> &svars;
    QString cardName;
    const bool &halted;
    // What the arms take from the resolver.
    const MillDeps &mill;
    const DestroyDeps &destroy;
    const DealDamageDeps &damage;
    TokenArmState &token;
    QSet<const Server_Card *> &plannedDiscarded;
    // What the arm decided.
    bool returns = false;  ///< the resolver returns plan()'s string (empty: a question is waiting)
    bool skipLink = false; ///< the link is done: on to the next one
};

/// A plan arm behind the effect handler registry (EffectHandlerRegistry::findArm()). plan() reads ctx.arm, appends to
/// its context's steps and sets EffectPlan::counts and EffectPlan::endsChain.
class ArmHandler : public EffectHandler
{
public:
    /// Whether this arm resolves @p link here; when it does not, the resolver refuses the link.
    [[nodiscard]] virtual bool claims(const rules::ScriptAbility &, const ArmLink &) const
    {
        return true;
    }
};

std::shared_ptr<const ArmHandler> makeMillArmHandler();
std::shared_ptr<const ArmHandler> makeLifeArmHandler();
std::shared_ptr<const ArmHandler> makeDestroyArmHandler();
std::shared_ptr<const ArmHandler> makeCounterSpellArmHandler();
std::shared_ptr<const ArmHandler> makeDealDamageArmHandler();
std::shared_ptr<const ArmHandler> makeTokenArmHandler();
std::shared_ptr<const ArmHandler> makeDiscardSacrificeArmHandler();
std::shared_ptr<const ArmHandler> makePumpArmHandler();

} // namespace resolvearms

#endif
