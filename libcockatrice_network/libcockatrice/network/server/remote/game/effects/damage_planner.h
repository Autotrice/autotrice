// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef SERVER_DAMAGE_PLANNER_H
#define SERVER_DAMAGE_PLANNER_H

// The damage planning of CardEffectResolver::resolve(): the refusals, prevention and replacement
// lines, redirects, excess damage and the Steps a DealDamage / DamageAll link appends. It is the resolver's own code
// moved out as is, its captured locals now members. The resolver keeps references to the state it reads afterwards.
// The batch entry point takes (source, target, amount) hits so combat can use the planner too.

#include "../effect_handler.h"
#include "../effect_support_damage.h"
#include "../server_prompt.h"
#include "damage_counter_removal.h"
#include "resolve_arms.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <libcockatrice/rules/card_script.h>
#include <memory>
#include <optional>
#include <tuple>

class Server_Card;
class Server_Game;
class Server_Player;

namespace damageplanner
{

using resolvearms::Step;
using resolvearms::Target;

/// A once-only Effect line prevented this damage, so its Effect is used up with the rest of the resolve; undo puts
/// it back where it was.
class RetireEffectEffect : public PlannedEffect
{
public:
    RetireEffectEffect(Server_Game *_game, int _effectId) : game(_game), effectId(_effectId)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override;

private:
    Server_Game *game;
    int effectId;
};

/// "you gain life equal to the damage prevented this way", for a once-only Effect line. Undone as a life step.
class GainPreventedLifeEffect : public PlannedEffect
{
public:
    GainPreventedLifeEffect(Server_Game *_game, int _playerId, int _amount)
        : game(_game), playerId(_playerId), amount(_amount)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override;

private:
    Server_Game *game;
    int playerId;
    int amount;
};

/// One damage hit of a batch: @p source deals @p amount to a permanent (card + the player whose battlefield it is on)
/// or to a player (card null).
struct DamageHit
{
    const Server_Card *source = nullptr;
    bool sourceMine = true;
    Server_Card *card = nullptr;
    Server_Player *player = nullptr;
    int amount = 0;
};

/// One assignment of a combat damage step, as the checks below read it. @p index is the position in
/// the step's plan; the victim card is null for damage to a player.
struct CombatHit
{
    int index = 0;
    const Server_Card *source = nullptr;
    Server_Player *controller = nullptr;
    Server_Player *victim = nullptr;
    Server_Card *victimCard = nullptr;
    int amount = 0;
};

/// One hit of a simultaneous damage event (CR 510.2, 120.3): combat damage, redirected damage or an Effect's
/// damage. The real source's keywords are read by the planner; @p poison, @p deathtouch, @p lifelink and
/// @p asCounters are explicit inputs (a plan or a replacement may already have fixed them, e.g. for a manual
/// combat assignment).
struct DamageEventHit
{
    const Server_Card *source = nullptr;
    Server_Player *sourceController = nullptr;
    int sourceControllerId = -1;
    Server_Player *victim = nullptr;
    Server_Card *victimCard = nullptr;
    int amount = 0;
    bool combat = false;
    bool sourceAttacking = false;
    bool unpreventable = false;
    bool poison = false;
    bool deathtouch = false;
    bool lifelink = false;
    bool asCounters = false;
    bool commander = false;
    bool redirected = false; ///< the hit was sent to a different victim by a redirect
    int retireEffectId = -1; ///< Once-only Effect used up by the redirect that produced this hit
};

/// What applying one hit of a damage event did.
struct DamageEventResult
{
    int dealt = 0;
    int marked = 0;
    bool lethal = false;
    bool deathtouchDamage = false;
    bool cardDamage = false;
    bool asCounters = false;
    int poisonCounters = 0;
    int lifeLost = 0;
    bool commanderDamage = false;
    int lifeGained = 0;
    bool prevented = false;
};

/// State the caller lends to an immediate damage event. @p record is the combat record the undo steps go into;
/// without it @p undoSteps receives them. @p damageEvents, when given, collects the DamageDone events for the
/// caller to offer once all the damage is dealt; otherwise each event is noted now. The callbacks connect the
/// combat plan's pre-made choices (counter removal) and its lethal-damage pass.
struct DamageEventOptions
{
    GameEventStorage *ges = nullptr;
    ResolveRecord *record = nullptr;
    QList<ResolveUndoStep> *undoSteps = nullptr;
    QList<TriggerEvent> *damageEvents = nullptr;
    QString *summary = nullptr;
    bool combat = false;
    /// CR 605.3: the damage is dealt where no prompt can wait (a mana ability's own damage). checkDamageEvent then
    /// also refuses a replacement line the planner can't apply, a redirect and a replacement body (each is a fresh
    /// event that may ask the player, CR 614.12, 616.1), so the player does it by hand.
    bool immediate = false;
    int noticePlayerId = -1;
    bool addDamageUndo = true;
    bool retireSpentShields = true;
    int *preventedTotal = nullptr;
    QSet<int> *effectsToRetire = nullptr;
    std::function<void(int playerId, int cardId, bool &applies, bool &useShield)> removal;
    std::function<void(Server_Player *controller, const QString &script, int amount)> addTokensOwed;
    QList<creaturedamage::Damaged> *damaged = nullptr;
    QMap<QPair<int, int>, QString> *damagedNames = nullptr;
    QList<QPair<Server_Player *, Server_Card *>> *noCountersLeft = nullptr;
};

/// Why a damage event can't be applied to @p hits, or empty. Reads the board only: nothing changes. The apply
/// function calls this too, so a refusal leaves the board untouched.
QString checkDamageEvent(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const QList<DamageEventHit> &hits,
                         const DamageEventOptions &options);
/// Applies @p hits as one simultaneous damage event: prevention, replacements and amount lines in order, then
/// damage/counters/loyalty/defense/poison, one shield counter per event and one lifelink gain per source for the
/// total it dealt (CR 702.15b). Returns the refusal, or empty.
QString applyDamageEvent(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const QList<DamageEventHit> &hits,
                         const DamageEventOptions &options,
                         QList<DamageEventResult> *results = nullptr);

/// What dealImmediateDamage did. @p steps are every undo step the damage recorded, life changes of every player
/// included, so undoing them takes the whole event back; @p events are the DamageDone events for the caller to offer.
struct ImmediateDamageOutcome
{
    int dealt = 0;
    QList<ResolveUndoStep> steps;
    QList<TriggerEvent> events;
};

/// Damage dealt where no prompt can wait: a mana ability's own damage (a painland's "deals 1 damage to you") resolves
/// as it is activated, with no stack and no player choice (CR 605.3). Why @p hit can't be dealt that way, or empty.
/// Reads the board only. Prevention shields and effects, "can't be prevented" (CR 615.12) and amount lines such as
/// doubling are the planner's own, applied by dealImmediateDamage. A redirect or a replacement body would be a fresh
/// event that may ask the player something (CR 614.12, 616.1), and a replacement line the planner can't apply is
/// unreadable: each of those is refused so the player does it by hand.
QString immediateDamageRefusal(Server_Game *game, const rules::CardScriptLibrary &library, const DamageEventHit &hit);

/// What a run of damage forecasts has used up so far: the events happen one after the other, and nothing on the board
/// changes while they are judged.
struct DamageForecastUse
{
    int shield = 0;     ///< how much the damaged player's prevention shields already stopped
    QList<int> effects; ///< the Effects whose once-only line already applied
};

/// What one immediate damage event to a player would do.
struct DamageForecast
{
    QString refusal;     ///< non-empty: the event would be refused (immediateDamageRefusal)
    bool known = false;  ///< false: it can't be told, so the caller keeps the printed amount
    int dealt = 0;       ///< the damage after prevention and amount lines
    int lifeLost = 0;    ///< the life it costs at most: a line that limits the loss isn't counted on
    bool usesUp = false; ///< a shield or a once-only line made it so, and the next event may not have it
};

/// The damage dealImmediateDamage would deal for @p hit (a player is the victim), asked from the same checks and lines.
/// Nothing changes and no gap is noted. @p use, when given, is what the events before this one used up; this event's
/// own use is added to it.
DamageForecast forecastImmediateDamage(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const DamageEventHit &hit,
                                       DamageForecastUse *use = nullptr);

/// Deals @p hit as one damage event right now (applyDamageEvent), after immediateDamageRefusal said it can. Returns the
/// refusal, or empty.
QString dealImmediateDamage(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            GameEventStorage &ges,
                            const DamageEventHit &hit,
                            ImmediateDamageOutcome &outcome);

/// The redirects of a combat damage step, found before anything changes. All the damage of the step is one event, so a
/// once-only Effect line that two hits would both redirect is refused. @p hasRemoval says whether a counter-removal
/// line applies to a victim card (a redirect with one is refused). @p onRedirect may refuse a redirect that applies
/// (non-empty return). The redirects that apply are put in @p redirects by hit index. Returns the refusal, or empty.
QString
planCombatRedirects(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const QList<CombatHit> &hits,
                    const std::function<bool(const Server_Player *, const Server_Card *)> &hasRemoval,
                    const std::function<QString(const CombatHit &, const effectsupport::DamageRedirect &)> &onRedirect,
                    QMap<int, effectsupport::DamageRedirect> &redirects);

/// Refuses when a "put counters instead" line's result on one of @p hits depends on the order a player picks, or
/// a line changes how the counters are put. Empty when the step can be planned.
QString
planCombatCountersInstead(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatHit> &hits);

/// Refuses when a once-only Effect line would stop the damage of more than one of @p hits, or competes with
/// another prevention. Empty when the step can be planned.
QString planCombatOnceOnly(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatHit> &hits);

/// CR 122.1c: a shield counter prevents all the damage that would be dealt to its permanent in one damage event, and
/// one counter is removed for it. The one place that rule lives: applyDamageEvent (which changes the board as it
/// goes) and DamagePlanner (which records steps that run later) both ask it.
class EventShieldCounters
{
public:
    /// The permanent holds a shield counter that applies (counter-based shields are an automated-game rule).
    static bool held(const Server_Game *game, const Server_Card *card);
    /// A later hit of this event on @p card is covered by the counter already spent for it, unless it can't be
    /// prevented.
    bool covers(const Server_Card *card, bool unpreventable) const
    {
        return card && !unpreventable && spentFor.contains(card);
    }
    /// The event's one shield counter for @p card is used.
    void spend(const Server_Card *card)
    {
        spentFor.insert(card);
    }
    void clear()
    {
        spentFor.clear();
    }

private:
    QSet<const Server_Card *> spentFor;
};

class DamagePlanner
{
public:
    /// Everything is borrowed from the resolver and must outlive the planner. @p ask is the resolver's prompt hook.
    DamagePlanner(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  const QList<Server_Player *> &players,
                  Server_Player *caster,
                  Server_Card *card,
                  Server_Card *sourcePermanent,
                  const rules::CardFace &face,
                  bool spellAscends,
                  QList<Step> &steps,
                  const QSet<const Server_Card *> &leaving,
                  std::function<bool(const PromptSpec &, QStringList &)> ask);

    // Planner state. The resolver reads and writes it through references.
    const bool bodyFirst; ///< a DamageBodyLine redirect is planned by planDamageRedirectBody instead of the gate
    Server_Card *effectDamageSource;
    int effectDamageSourceController;
    QMap<Server_Card *, int> plannedDamage;
    QMap<Server_Card *, int> plannedMaxSingle; ///< the most one damage hit (one source) puts on a creature in this plan
    QMap<Server_Card *, int> plannedPrevented; ///< Damage the shields already stop in this plan
    QMap<Server_Player *, int> plannedPlayerPrevented; ///< the same for shields on players (card id -1)
    QMap<Server_Card *, int> plannedCounterLoss;       ///< +1/+1 counters lost to prevented damage in this plan
    QSet<Server_Card *> damageCounterCards;            ///< damage replaced by -1/-1 counters this plan (lethal check)
    QList<Server_Card *> damageOrder;
    QMap<Server_Card *, Server_Player *> damageController;
    // The source's keywords, as the damageRefusal read them, so the planned damage applies Infect and Wither.
    QStringList damageKeywords;
    /// Creatures a planned damage hit with Deathtouch dealt damage to (the lethal pass sees them as lethal, CR 702.2b).
    QSet<Server_Card *> deathtouchDamaged;
    void markDeathtouchDamage(Server_Card *card);
    /// Adds @p amount dealt by the current damage source to the lifelink life gain of the current damage event
    /// (CR 702.15b). All hits one source deals at once are one gain: flushLifelink appends its step.
    void gainLifelink(int amount);
    void clearLifelink();
    void flushLifelink();
    struct PendingLifelink
    {
        const Server_Card *source = nullptr;
        int controllerId = -1;
        int amount = 0;
    };
    QList<PendingLifelink> pendingLifelink;
    // Set while a link's remembered DamageSource$ deals the damage, so its steps name it to DamageDone triggers.
    bool eventSourceNamed = false;
    // The victim player's id is set when the damage was to a player (Mode$ DamagePreventedOnce), else -1.
    QList<std::tuple<Server_Card *, int, QString, int>> effectPrevented;
    // A once-only Effect line is used up by the damage it prevents, in this resolve's steps; the Effects used up
    // already are not asked again, and a competing prevention is refused (the order is the player's to choose).
    QList<int> retiredEffects;
    // One DealDamage/DamageAll link snapshots the retired list once, so every creature and player it hits sees
    // the same once-only doublers and preventions. Empty outside a damage link.
    std::optional<QList<int>> damageLinkRetired;
    QString effectRefusal;
    // One dealBatch is one simultaneous damage event (CR 120.2, 510.2): what a card takes from several sources of
    // it is judged once. The "prevent that damage and remove a counter" outcome of each such card, taken by its
    // first hit; the cards a shield counter (CR 122.1c) covers once for the event and the Prevent step that counter's
    // removal is merged into.
    QHash<Server_Card *, damagecounters::Outcome> eventRemoval;
    QSet<Server_Card *> eventShieldCards;
    /// A shield-counter permanent's counter line, judged for the event's hits that can't be prevented (the shield does
    /// not stop those, CR 615.12); the first such hit takes it.
    QHash<Server_Card *, damagecounters::Outcome> eventLineAfterShield;
    QHash<Server_Card *, qsizetype> eventShieldStep;
    EventShieldCounters eventShields;
    // The current DealDamage / DamageAll link says `NoPrevention$ True`: its damage is dealt in full (CR 615.12),
    // whatever shields or prevention lines would stop it.
    bool damageUnpreventable = false;
    // What is left of @p amount after face-up permanents' doubling and "prevent N" lines and the
    // victim's prevention shield. A prevented part gets its notice like an Effect's prevention; the doubling needs
    // none (the Step carries the final amount). The shield is ordered with the other lines (it comes off before
    // any doubling), so the Prevent step for what it stops is planned here, not by the caller.
    // @p keepShield leaves the shield out of it (the victim's controller chose to lose counters instead).
    // Set when the order of the lines on this damage is a player's choice; the callers that damage a card
    // refuse.
    QString replacedRefusal;
    QList<Server_Card *> damagedByLink; ///< The permanents the current DealDamage / DamageAll link really damages
    QList<Server_Player *> damagedPlayersByLink; ///< the players the same link really damages (RememberDamaged)
    int damageDealtByLink = 0;       ///< the damage the same link really deals, after prevention (RememberAmount)
    bool rememberAmountLink = false; ///< the current link has RememberAmount$: a redirect body's damage is not counted
    // the current DealDamage / DamageAll link's excess settings (CR 120.4a). `excessSVar` stores the
    // damage beyond lethal for later links, `excessDamageTo` sends it to the damaged permanent's controller instead,
    // and the totals are written once the link's targets are dealt with.
    QString excessSVar;
    QString excessSVarCondition;
    QString excessDamageTo;
    QString excessDamageCondition;
    int excessStored = 0;
    int excessRedirected = 0;
    std::function<QString(Server_Player *, int)> dealExcessToPlayer;
    /// The P/T change earlier links of this resolve plan (EffectPlanContext::plannedPtDelta), read by the excess damage
    /// of a handler's batch so a creature pumped earlier is measured at its planned toughness. Empty: none planned.
    std::function<void(const Server_Card *, int &power, int &toughness, bool gainsOnly)> plannedPt;

    // --- planning ---
    QString damageRefusal(const Server_Card *source = nullptr,
                          bool sourceMine = true,
                          const QString &damageApi = {},
                          const rules::CardFacts *lastKnown = nullptr);
    /// The refusal for one hit of the damage damageRefusal let through: a replacement line the server can't apply may
    /// be about it. The planners below ask it themselves; a caller that sends a player's damage elsewhere or prevents
    /// it first asks before that. Empty for no damage.
    QString hitRefusal(const Server_Player *victim, const Server_Card *victimCard, int amount) const;
    void nameEventSource(Step &step);
    bool preventedByEffect(Server_Player *victim, Server_Card *victimCard, int amount);
    int replacedByPermanents(Server_Player *victim,
                             Server_Card *victimCard,
                             int amount,
                             bool keepShield = false,
                             const QList<int> *stepRetired = nullptr);
    bool divideAmong(const QList<Target> &hit,
                     int total,
                     const QString &what,
                     QList<int> &split,
                     Server_Player *responder = nullptr,
                     int minEach = 1);
    QString damageCardDirect(Server_Card *permanent, Server_Player *battlefield, int amount);
    void useUpEffect(int effectId);
    void markPlannedDamage(Server_Card *c, int amount);
    QString damageCard(Server_Card *permanent, Server_Player *battlefield, int amount);
    /// Plans @p amount of damage to each of @p to: replacement bodies, redirects, prevention and amount lines, then the
    /// life loss or poison. The only way to damage a player. @p context is what a replacement body is planned with
    /// (null: the planner's own, as for a permanent).
    QString damagePlayers(const QList<Server_Player *> &to, int amount, const EffectPlanContext *context = nullptr);

    /// The refusal for the damage @p source would deal (empty: it can be planned); the same as damageRefusal.
    QString refusal(const Server_Card *source, bool sourceMine = true, const QString &damageApi = {});
    /// Splits @p total among @p targets through a DIVIDE prompt; false while the prompt is pending or refused.
    bool divide(const QList<Target> &targets, int total, QList<int> &split);
    /// Starts a DealDamage / DamageAll link: clears what the previous link counted.
    void beginLink(const rules::ScriptAbility &link);
    /// Plans a batch of hits, each dealt by its own source; stops at the first refusal.
    QString dealBatch(const QList<DamageHit> &hits);

    /// The once-only Effects used up so far, or the link's snapshot of them while a link runs.
    QList<int> linkRetired() const;

private:
    /// The life loss or poison itself, once damagePlayers has applied everything that changes the damage.
    QString applyPlayerDamage(const QList<Server_Player *> &to, int hurt);
    QString dealRedirected(const effectsupport::DamageRedirect &redirect, int amount);
    /// Appends a step that deals damage, naming its source and controller to DamageDone triggers.
    void appendDamage(Step step);
    /// The context a replacement body is planned with; @p asking is set when its question stays unanswered.
    EffectPlanContext bodyContext(bool &asking);
    /// Notes that the current source's damage uses up a once-only Effect line (see onceContested).
    void noteOnceOnly(int effectId);
    /// Makes the source of @p hit and its controller the current ones.
    void enterHit(const DamageHit &hit, int defaultController);
    /// Why the prevention shields of the one victim of @p hits, from several sources, can't be planned, or empty.
    QString sharedShieldRefusal(const QList<DamageHit> &hits, int defaultController);

    int batchHits = 0;                            ///< the hits of the batch being dealt (0 outside dealBatch)
    QSet<const Server_Card *> batchTakers;        ///< the cards this batch hits, or that it redirected a hit to
    QSet<const Server_Player *> batchChained;     ///< the players whose damage in this batch a body chain replaced
    QHash<int, const Server_Card *> onceOnlyUser; ///< the source whose damage in this batch used each once-only Effect
    bool onceContested = false;                   ///< two sources of this batch would use the same one
    Server_Game *game;
    const rules::CardScriptLibrary &library;
    const QList<Server_Player *> &players;
    Server_Player *caster;
    Server_Card *card;
    Server_Card *sourcePermanent;
    const rules::CardFace &face;
    bool spellAscends;
    QList<Step> &steps;
    const QSet<const Server_Card *> &leaving;
    std::function<bool(const PromptSpec &, QStringList &)> ask;
    // The damage damageRefusal let through last, for hitRefusal.
    bool gateHits = false;
    bool gateSourceKnown = false; ///< effectDamageSource is the source it was asked about, read live
    QString gateApi;
};

/// True when a keyword read returned @p unknown with either @p unscopedUnknown or a damage-changing keyword
/// (Lifelink, Deathtouch, Infect, Wither) in @p uncertain.
bool keywordStateInDoubt(bool unknown, bool unscopedUnknown, const QStringList &uncertain);

/// True when a damage source's keyword state cannot be trusted for damage planning: either keywordsKnown is false, or
/// keywordsIncomplete is true and @p liveSource is null, off the battlefield, or combatKeywordsOf reports an unscoped
/// unknown or an uncertain damage-changing keyword (Lifelink, Deathtouch, Infect, Wither).
bool damageKeywordsInDoubt(const rules::CardScriptLibrary &library,
                           const Server_Card *liveSource,
                           bool keywordsKnown,
                           bool keywordsIncomplete);

} // namespace damageplanner

#endif
