// C1-3: plans the `ReplaceWith$ <DB$ ...>` body of a replacement effect (a rules::ReplacementSpec::runChain) as an
// ordinary handler chain. There is no caller yet: later C1 slices add the APIs to the allow-list and call this from the
// draw gate.

#ifndef REPLACEMENT_BODY_H
#define REPLACEMENT_BODY_H

#include "../effect_handler.h"
#include "../effect_support_damage.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

namespace rules
{
struct CardFace;
struct ReplacementSpec;
} // namespace rules

namespace effectsupport
{
struct DrawReplacementPlan;
struct MoveFollowUp;
struct ReplacementUse;
} // namespace effectsupport

namespace effecthandlers
{

/// The longest body chain the planner accepts.
constexpr int kMaxReplacementBodyLinks = 8;

/// #2054: the cards the Draw and Mill links of replacement bodies already planned in one resolve take, per player, so
/// a later body's Draw link (and the resolver's own later draws) read the hand and library they leave. Body draws are
/// not in EffectPlanContext::plannedDrawn.
struct ChainLibraryUse
{
    QHash<const Server_Player *, int> drawn;
    QHash<const Server_Player *, int> milled;
    /// #4441: the libraries the links of bodies planned so far use (draw from, mill, look at or change). A body the
    /// server can't read uses every player's.
    QSet<const Server_Player *> used;
    /// #4433: the libraries whose top cards a Dig or DigUntil body read at plan time. Nothing else may use them after.
    QSet<const Server_Player *> dug;
    /// #4433: the libraries the other draws of a Draw link used. A Dig body can't trust the top of one of these.
    QSet<const Server_Player *> usedByOtherDraws;
    /// t8-597: the last RemoveCounter link that remembers what it removed (`RememberRemoved$ True`): the card, the
    /// counters it held before the removal and the number asked for. A later `Sacrifice` gated on "fewer removed
    /// than asked" reads these at plan time (the counters come off when the plan runs, not before).
    Server_Card *removedFrom = nullptr;
    int removedBefore = 0;
    int removedWanted = 0;
};

struct ReplacementBodyRequest
{
    const EffectPlanContext &outer; ///< ask, tokensPlanned, isLeaving..., plannedDrawn of the resolve being planned
    Server_Card *source = nullptr;  ///< the replacing permanent
    Server_Player *controller = nullptr;     ///< "You" for the body
    Server_Player *replacedPlayer = nullptr; ///< whose event it was
    const rules::CardFace &face;             ///< SVars of the replacing permanent
    const rules::ReplacementSpec &spec;
    /// #2054: the index of the replacing line in @ref face's replacements, when the body replaces a draw. A Draw link
    /// of the body is a new draw that goes through the draw gate with this line already used (CR 614.5). -1 when the
    /// line is not a draw replacement (or not known).
    int lineIndex = -1;
    /// #2054: the replacement lines already applied to the event this body replaces (CR 614.5); a Draw link of the
    /// body keeps them used, beside @ref lineIndex. Null when none.
    const QSet<effectsupport::ReplacementUse> *usedReplacements = nullptr;
    /// #2054: what earlier bodies of the same resolve drew and milled; the body adds its own. Null: this body alone.
    ChainLibraryUse *chainUse = nullptr;
    /// #2054: the cards the resolver's own earlier Draw and Mill links take off each library (not counting bodies,
    /// whose cards are in @ref chainUse: a card is in one of the two, never in both).
    /// Null: EffectPlanContext::plannedDrawn stands in for it.
    const QHash<const Server_Player *, int> *libraryTakenBefore = nullptr;
    /// Production code leaves this true: only APIs ReplacementSpec::bodySupported allows run. Tests that exercise the
    /// planner before any API is enabled switch it off.
    bool enforceAllowList = true;
    /// C1-6: an earlier link of this resolve already draws from or mills this library, or replaced another draw with
    /// a body that reads it. A Dig body would then look at the wrong top cards, so it is refused.
    bool libraryChangedBefore = false;
    /// C1-6: a later link of the outer chain reads, draws from or changes a library. A Dig body is refused then.
    bool libraryTouchedLater = false;
    /// S2a1: cards an earlier step of this resolve already remembered (a Moved replacement's exiled card, named
    /// `Remembered` by its follow-up links). They count as produced, so a link may read them.
    QList<Server_Card *> seededRemembered;
    /// t8-484: the number an earlier part of the replacement remembered (the counters a damage-removal line took
    /// off), read by the body's `Count$RememberedNumber` / `Count$RememberedSize` / `Remembered$Amount`. -1: none.
    int seededRememberedAmount = -1;
    /// t8-438d: the number an Effect holding the replacement line stamped with `SetChosenNumber$`, read by the body
    /// as `Count$ChosenNumber`.
    std::optional<int> seededChosenNumber;
    /// t8-438d: the caller retires the Effect holding the line after the body, so the body's own self-exile tail
    /// link is not planned.
    bool effectRetiredByCaller = false;
    /// S2b: the damage a DamageBodyLine replaces, and the controller of its source (a redirect body sends it
    /// elsewhere).
    int replacedAmount = 0;
    int replacedSourceControllerId = -1;
    /// S2b: the replaced damage is combat damage, so the redirected damage stays combat for `IsCombat$` lines and
    /// `Mode$ DamageDone | IsCombat$ True` watchers.
    bool combat = false;
    /// S6: the replaced damage can't be prevented (CR 615.12), so its redirect stays unpreventable.
    bool unpreventable = false;
    /// S2b: the damage's source card, so the redirected damage can be prevented, note DamageDone triggers and be
    /// judged for infect or commander damage.
    Server_Card *replacedSourceCard = nullptr;
    /// Combat's redirect routing: name the destination instead of planning a RedirectDamageEffect.
    bool captureRedirect = false;
    Server_Player **redirectPlayerOut = nullptr;
    Server_Card **redirectCardOut = nullptr;
    int *redirectAmountOut = nullptr;
    /// S5b: what a replacing Effect remembers, when the line is held by an Effect (@ref hasRemembered). A permanent's
    /// own line leaves it false and its memory is read from the card.
    QList<Server_Card *> rememberedCards;
    QList<int> rememberedPlayers;
    bool hasRemembered = false;
    /// t8-597: the Effect that holds the line (-1: a permanent's own). A body ending in the self-exile tail retires it.
    int retireEffectId = -1;
    /// t8-832: the Effect that holds a Draw line, so a body reading `Imprinted` finds what that Effect imprinted.
    int heldEffectId = -1;
};

/// Plans every link of the body (`spec.runChain()`, followed through `SubAbility$`) with a context built fresh from
/// @p request, changing nothing. Returns why the body is refused, or an empty string with @p out filled. A refusal
/// leaves @p out empty. When a handler's question has not been answered yet it returns an empty string with the
/// effects planned so far, like a handler's plan(), and the resolver reports the question.
/// Every returned effect clears the active evaluation cache around its run.
QString planReplacementBody(const ReplacementBodyRequest &request, QList<std::shared_ptr<PlannedEffect>> &out);

/// C1-10: turns the outcomes of a replaced draw (planDrawReplacement with DrawBodies::Allow) into planned effects, for
/// a handler that plans its own draw. A plain outcome becomes @p makeDraw(who, amount); a body outcome asks "may" first
/// when its line is optional, then plans the body. Bodies run in outcome order. Changes nothing. Returns the refusal
/// (the gap is recorded), or an empty string with @p out filled; when a question is not answered yet it returns an
/// empty string with what was planned so far, and the resolver reports the question.
/// A Dig body is allowed only when EffectPlanContext::libraryChangedBefore / libraryTouchedLater are clear (the
/// resolver fills them from the other links of the chain), it is the only outcome that uses a library, and no other
/// draw of the link used the library it reads (ChainLibraryUse::usedByOtherDraws).
/// @p noteDraw counts each plain draw where the caller keeps its draws (the ledger); without it they count in
/// EffectPlanContext::chainUse. Never both, or a later draw sees the card gone twice (#4432).
QString planDrawOutcomes(const EffectPlanContext &ctx,
                         Server_Player *drawer,
                         const effectsupport::DrawReplacementPlan &plan,
                         const std::function<std::shared_ptr<PlannedEffect>(Server_Player *who, int amount)> &makeDraw,
                         QList<std::shared_ptr<PlannedEffect>> &out,
                         const std::function<void(Server_Player *who, int amount)> &noteDraw = {});

/// S2b: what the DamageBodyLine of one damage event did when planned by planDamageRedirectBody.
struct DamageRedirectBodyPlan
{
    bool applied = false; ///< a body replaces the damage (its effects are in @ref effects)
    int redirected = 0;   ///< how much of the damage the body sends elsewhere (the rest is dealt normally)
    /// t8-482: the body updates the event instead of replacing it (`ReplacementResult$ Updated`): its effects run
    /// and the damage is still dealt afterwards.
    bool updated = false;
    /// The Effect of a "the next time" line, which the caller uses up with this damage event; -1 when none is.
    int retireEffectId = -1;
    bool chain = false; ///< the body is a chain of links, which may read or move cards
    QString refusal;    ///< why the damage stays manual (already in the gap log)
    QList<std::shared_ptr<PlannedEffect>> effects;
    /// S2b: where a Redirect body sends the damage, when planDamageRedirectBody was asked to capture it.
    Server_Player *redirectPlayer = nullptr;
    Server_Card *redirectCard = nullptr;
};

/// S2b: plans the `ReplaceEffect | VarName$ Affected` or `ReplaceSplitDamage` body of the permanent-hosted
/// DamageBodyLine that applies to this damage to a player, through planReplacementBody. t5b also plans a run-chain
/// body (`DamageBody::Chain`) here, with the damage bound as `ReplaceCount$DamageAmount`. A plain redirect to the
/// holder (C3a) and the Mill/GainLife/PutCounter bodies (C3b) are not planned here: they keep their own paths.
/// @p combat: the damage is combat damage (the line's `IsCombat$` filter).
/// @p damageSource: the card that deals the damage, when it is not @p source (an Effect-held line's holder is the
/// Effect's card, not the damage's source): the held-set selectors are matched against it.
/// @p spent: the once-only Effects the caller used up already in this resolve; their lines no longer apply.
DamageRedirectBodyPlan planDamageRedirectBody(Server_Game *game,
                                              const rules::CardScriptLibrary &library,
                                              const QList<Server_Player *> &players,
                                              const EffectPlanContext &outer,
                                              Server_Card *source,
                                              int sourceControllerId,
                                              Server_Player *victim,
                                              const Server_Card *victimCard,
                                              int amount,
                                              bool combat,
                                              const Server_Card *damageSource,
                                              const QList<int> &spent = {},
                                              bool unpreventable = false,
                                              bool captureRedirect = false);

/// S2b: true when a permanent holds a redirect DamageBodyLine (and no Effect holds one, which stays manual). Callers
/// use it to decide whether the damage gate may let the event through to planDamageRedirectBody.
bool hasDamageRedirectBody(Server_Game *game, const rules::CardScriptLibrary &library);

/// S2a1: plans the follow-up links of a Moved replacement body (see effectsupport::MoveFollowUp) as an ordinary
/// chain, with the moved card seeded as `Remembered` and the face's `ReplacedCard` references rewritten to it.
/// @p controller: the replacing line's controller ("You" for the body); @p replacedPlayer: the player whose card
/// moved. Returns the refusal, or an empty string with @p out filled.
QString planMoveBodyFollowUp(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const QList<Server_Player *> &players,
                             const std::function<bool(const PromptSpec &, QStringList &)> &ask,
                             const effectsupport::MoveFollowUp &followUp,
                             Server_Player *controller,
                             Server_Player *replacedPlayer,
                             QList<std::shared_ptr<PlannedEffect>> &out);

/// C3b/B1: runs the Mill / GainLife / PutCounter body of a `DamageDone | ReplaceWith$` line (CR 614.1, 615): the
/// damage is not dealt and the body works on @p targets with @p amount. Each change is recorded in @p steps for undo.
/// Returns what happened, one phrase per target ("X gains 3 life"), for the deal's notice. The caller has already
/// planned that nothing replaces the body's own moves, life gain or counters.
QStringList runDamageReplacementBody(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     const effectsupport::DamageBodyHit &hit,
                                     const QList<Server_Player *> &targets,
                                     int amount,
                                     GameEventStorage &ges,
                                     QList<ResolveUndoStep> &steps);

} // namespace effecthandlers

#endif
