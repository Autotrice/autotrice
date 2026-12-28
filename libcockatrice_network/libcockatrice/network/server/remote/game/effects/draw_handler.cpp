// Draw: the resolve side, for every form. The support side is libcockatrice/rules/effects/draw.cpp (the draw
// replacements are read by effectsupport::planDrawReplacement).
//
// Each drawer is planned in order, and each one's questions are asked in that order: its OptionalDecider "may draw",
// then its Upto "how many", then the questions its draw replacements ask (an optional body, a skipped draw, a body's
// own prompts). A plain draw is the resolver's own Draw step (late amounts, guards and the undo are the resolver's);
// RememberDrawn$ and replaced draws are planned effects that draw like any draw (RememberedDrawEffect). A replaced
// draw runs the body's effects, a replaced draw remembers nothing, and a plain draw from a library a body may have
// changed is refused when its cards are remembered, since the top of that library is no longer known. What earlier
// links and earlier replacement bodies of the chain already took off a library is read from the ledger and
// EffectPlanContext::chainUse, so the draw check sees the hand and library they leave. A draw planned here is counted
// once, by DrawState::noteDrawn: in the ledger, or in chainUse inside a body, where there is no ledger.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "library_ledger.h"
#include "replacement_body.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

/// Draw with RememberDrawn$: the same draw, undo step and Drawn events as the resolver's own.
class RememberedDrawEffect : public PlannedEffect
{
public:
    RememberedDrawEffect(QList<Server_Player *> _players,
                         QList<int> _amounts,
                         QList<int> _lifeLosses,
                         bool _reveal = false)
        : players(std::move(_players)), amounts(std::move(_amounts)), lifeLosses(std::move(_lifeLosses)),
          reveal(_reveal)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            Server_Player *p = players.at(i);
            const int amount = amounts.value(i);
            const int loseLife = lifeLosses.value(i);
            const Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
            if (!hand) {
                continue;
            }
            if (amount > 0) {
                QSet<int> before;
                for (const Server_Card *c : hand->getCards()) {
                    before.insert(c->getId());
                }
                p->drawCards(ges, amount);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Draw;
                step.playerId = p->getPlayerId();
                for (const Server_Card *c : hand->getCards()) {
                    if (!before.contains(c->getId())) {
                        step.drawnCardIds.append(c->getId());
                    }
                }
                if (!step.drawnCardIds.isEmpty()) {
                    undoSteps.append(step);
                    p->noteDrawEvents(step.drawnCardIds.size());
                    if (reveal) {
                        effectsupport::noteRevealedDraw(ges, p, step.drawnCardIds);
                    }
                }
            }
            if (loseLife > 0) {
                ResolveUndoStep lifeStep;
                mutators::changeLife(p, ges, -loseLife, &lifeStep);
                if (lifeStep.lifeDelta != 0) {
                    undoSteps.append(lifeStep);
                }
            }
        }
    }

private:
    QList<Server_Player *> players;
    QList<int> amounts;
    QList<int> lifeLosses;
    bool reveal = false; ///< DRAW-REVEAL: the drawn cards are shown to everyone
};

/// "Each opponent of the remembered owner draws": the players it skips are asked nothing and draw nothing.
bool drawsAbstainers(const rules::ScriptAbility &link)
{
    return link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("OppNonRememberedOwner");
}

class DrawHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("Draw");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Draw")};
    }

    bool multipleTargets() const override
    {
        return true; // "you and target opponent each draw"
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<Server_Player *> affected;
        if (!drawsAbstainers(link)) {
            // Every targeted player draws ("you and target opponent each draw" for TargetedAndYou).
            if (const QString why = definedresolver::affectedPlayers(link, ctx, affected); !why.isEmpty()) {
                return why;
            }
            if (ctx.targeted && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TargetedAndYou") &&
                ctx.caster && ctx.caster != ctx.targetPlayer) {
                affected.prepend(ctx.caster);
            }
        } else {
            // "each opponent who didn't": the opponents who own none of the remembered cards.
            if (!ctx.remembered || !ctx.remembered->produced || !ctx.definedPlayers) {
                return QStringLiteral("this draws by what was remembered, which the server doesn't have; "
                                      "resolve it by hand");
            }
            affected = ctx.definedPlayers(QStringLiteral("Opponent"));
            for (const Server_Card *card : ctx.remembered->cards) {
                // The cards have not moved yet (or are on their owner's battlefield), so the zone names the owner.
                if (card && card->getZone()) {
                    affected.removeAll(card->getZone()->getPlayer());
                }
            }
        }
        return planDraw(link, ctx, out, affected);
    }

    // A Draw never records a step of its own: the resolver's Draw step and RememberedDrawEffect carry their own undo.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }

private:
    /// One drawer that really draws: what it draws, and the effects its replacements plan (none for a plain draw).
    struct Drawer
    {
        Server_Player *who = nullptr;
        int draws = 0;
        int loseLife = 0;
        QList<std::shared_ptr<PlannedEffect>> effects;
        bool plain = true;
    };

    /// What the drawers planned so far changed: shared by every drawer of one link.
    struct DrawState
    {
        const rules::ScriptAbility &link;
        const EffectPlanContext &ctx;
        bool remember = false;                   ///< RememberDrawn$: the cards that are really drawn are remembered
        bool reveal = false;                     ///< DRAW-REVEAL: the drawn cards are shown to everyone
        QHash<const Server_Player *, int> taken; ///< cards this link takes off each library, when no ledger counts them
        QSet<const Server_Player *> ownTouched;
        QSet<const Server_Player *> &touched; ///< libraries a planned body may have used, earlier links included
        effecthandlers::ChainLibraryUse ownBodies;
        effecthandlers::ChainLibraryUse &bodies; ///< what the replacement bodies use; `used` is the current drawer's
        QSet<const Server_Player *> drawnFrom;   ///< libraries the current drawer's plain draws take cards from
        QSet<const Server_Player *> usedBefore;  ///< `bodies.used` and `bodies.dug` before the current drawer
        QSet<const Server_Player *> dugBefore;

        DrawState(const rules::ScriptAbility &_link, const EffectPlanContext &_ctx)
            : link(_link), ctx(_ctx), remember(_ctx.remembered && _link.has(QStringLiteral("RememberDrawn"))),
              reveal(_link.has(QStringLiteral("Reveal"))),
              touched(_ctx.libraryTouched ? *_ctx.libraryTouched : ownTouched),
              bodies(_ctx.chainUse ? *_ctx.chainUse : ownBodies)
        {
        }

        /// Whether this link is part of a replacement body itself. `bodies.used` has that body's earlier links then,
        /// whose cards takenFrom() already counts.
        bool inBody() const
        {
            return bool(ctx.bodyDrawCheck);
        }

        /// #4441: whether a body used @p who's library, so which cards their next draw takes isn't known.
        bool topUnknown(const Server_Player *who) const
        {
            return touched.contains(who) || bodies.used.contains(who) || (!inBody() && usedBefore.contains(who));
        }

        /// #4433: starts and ends the plan of one drawer, to know which libraries that drawer's draw uses.
        void beginDrawer()
        {
            usedBefore = bodies.used;
            dugBefore = bodies.dug;
            bodies.used.clear();
            drawnFrom.clear();
        }

        /// Returns why the drawer's draw can't follow the ones before it, or an empty string.
        QString endDrawer()
        {
            const QSet<const Server_Player *> uses = bodies.used + drawnFrom;
            touched.unite(bodies.used);
            // Inside a body this link's plain draws are the body's own.
            bodies.used = usedBefore + (inBody() ? uses : bodies.used);
            bodies.usedByOtherDraws.unite(uses);
            // A body's own links may draw what its Dig put back on top; the draw it replaces is judged as a whole.
            if (!inBody() && uses.intersects(dugBefore)) {
                return refuse(QStringLiteral("this draw uses a library a draw replacement looked at earlier in this "
                                             "effect; draw by hand"));
            }
            return {};
        }

        QString refuse(const QString &reason) const
        {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }

        /// How many cards the plan already takes off the top of @p who's library.
        int takenFrom(const Server_Player *who) const
        {
            return (ctx.libraryTaken ? ctx.libraryTaken->value(who) : 0) + taken.value(who);
        }

        /// #4432: counts a planned draw, the only place that does. The ledger holds the resolver's own draws; inside
        /// a replacement body there is none, and the draw counts toward what the body's chain took.
        void noteDrawn(Server_Player *who, int count)
        {
            if (count <= 0) {
                return;
            }
            drawnFrom.insert(who);
            if (ctx.libraryPlan) {
                ctx.libraryPlan->noteDrawn(who, count); // EffectPlanContext::libraryTaken reads the ledger
                return;
            }
            const Server_CardZone *deck = who->getZones().value(ZoneNames::DECK);
            const int size = deck ? int(deck->getCards().size()) : 0;
            const int took = qMax(0, qMin(count, size - takenFrom(who)));
            taken[who] += took;
            if (ctx.chainUse) {
                ctx.chainUse->drawn[who] += took;
            }
        }

        /// A draw that runs as an effect: the resolver finds no Draw step for it when it counts what was asked for.
        void noteEffectDraw(const Server_Player *who, int count) const
        {
            if (ctx.libraryPlan) {
                ctx.libraryPlan->drawnByEffect[who] += count;
            }
        }

        /// RememberDrawn$: remembers the cards a draw of @p count takes. Call it before noteDrawn().
        void rememberDrawn(const Server_Player *who, int count) const
        {
            const Server_CardZone *deck = who->getZones().value(ZoneNames::DECK);
            const int start = takenFrom(who);
            const int size = deck ? int(deck->getCards().size()) : 0;
            for (int i = start; i < qMin(size, start + count); ++i) {
                ctx.remembered->cards.append(deck->getCards().at(i));
            }
        }

        /// The draw check for @p who's next draw: what earlier links, and the cards replacement bodies planned earlier
        /// draw and mill (#2054), take. They are still in the library, but count as drawn or gone.
        effectsupport::DrawCheckContext checkFor(const Server_Player *who) const
        {
            const auto planned = [this](const Server_Player *player) {
                return ctx.libraryPlan
                           ? ctx.libraryPlan->checkFor(player, ctx.chainUse ? ctx.chainUse->drawn.value(player) : 0,
                                                       ctx.chainUse ? ctx.chainUse->milled.value(player) : 0)
                           : effectsupport::DrawCheckContext();
            };
            effectsupport::DrawCheckContext check = planned(who);
            for (const Server_Player *other : ctx.players) {
                if (other != who) {
                    const effectsupport::DrawCheckContext each = planned(other);
                    check.others.insert(other, {each.handSizeDelta, each.librarySizeDelta, each.drawnThisTurnDelta});
                }
            }
            if (ctx.bodyDrawCheck) {
                ctx.bodyDrawCheck(who, check); // a body's draw: its used lines and what the chain already took
            }
            return check;
        }
    };

    /// Plans @p drawer's replaced draw (C1-10): its outcomes in order, each drawer's cards, then its life loss. Sets
    /// @p pending when a question is still open.
    static QString
    planReplaced(DrawState &st, Drawer &drawer, const effectsupport::DrawReplacementPlan &drawPlan, bool &pending)
    {
        const EffectPlanContext &ctx = st.ctx;
        Server_Player *p = drawer.who;
        EffectPlanContext drawCtx = ctx;
        drawCtx.chainUse = &st.bodies;
        const auto open = std::make_shared<bool>(false);
        if (ctx.ask) {
            const auto askOuter = ctx.ask;
            // Planned effects may keep this closure, so the flag lives as long as they do.
            drawCtx.ask = [open, askOuter](const PromptSpec &spec, QStringList &keys) {
                const bool answered = askOuter(spec, keys);
                *open = *open || !answered;
                return answered;
            };
        }
        if (ctx.libraryBodyRan) {
            for (const effectsupport::DrawOutcome &outcome : drawPlan.outcomes) {
                if (outcome.body) {
                    ctx.libraryBodyRan->insert(p);
                }
            }
        }
        const bool reveal = st.reveal;
        QString refusal;
        const QString reason = effecthandlers::planDrawOutcomes(
            drawCtx, p, drawPlan,
            [reveal](Server_Player *who, int count) -> std::shared_ptr<PlannedEffect> {
                return std::make_shared<RememberedDrawEffect>(QList<Server_Player *>{who}, QList<int>{count},
                                                              QList<int>{0}, reveal);
            },
            drawer.effects,
            [&st, &refusal](Server_Player *who, int count) {
                // Called in outcome order, so the bodies that run before this draw are planned already.
                if (st.remember && st.topUnknown(who)) {
                    if (refusal.isEmpty()) {
                        refusal = st.refuse(QStringLiteral("a draw replacement changes this draw in a way the server "
                                                           "can't follow here; draw by hand"));
                    }
                } else if (st.remember) {
                    st.rememberDrawn(who, count);
                }
                st.noteDrawn(who, count);
                st.noteEffectDraw(who, count);
            });
        pending = pending || *open;
        return reason.isEmpty() ? refusal : reason;
    }

    /// The questions of one drawer: OptionalDecider "may draw", then Upto "how many". @p amount is how many it
    /// draws; @p skip is set when it draws nothing at all (declined, or picked 0). Returns false (with @p result set,
    /// empty when the question is open) when the plan stops here.
    static bool askDrawer(const DrawState &st,
                          Server_Player *p,
                          int numCards,
                          int &amount,
                          bool &skip,
                          QString &result,
                          bool askMay = true,
                          bool askHowMany = true)
    {
        const EffectPlanContext &ctx = st.ctx;
        const rules::ScriptAbility &link = st.link;
        const QString decider = link.param(QStringLiteral("OptionalDecider")).trimmed();
        const bool upto = link.param(QStringLiteral("Upto")).trimmed() == QLatin1String("True");
        amount = numCards;
        skip = false;
        if ((!decider.isEmpty() || upto) && !ctx.ask) {
            result = st.refuse(QStringLiteral("this draw is up to a player the server can't ask; draw by hand"));
            return false;
        }
        // S4c2: OptionalDecider$ True / Opponent: each drawer answers its own "may draw", one answer per player.
        if (askMay && !decider.isEmpty()) {
            if (decider == QLatin1String("Opponent") && p == ctx.caster) {
                result = st.refuse(QStringLiteral("this draw is up to an opponent, but you would draw; draw by hand"));
                return false;
            }
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.responderId = p->getPlayerId();
            may.text = QStringLiteral("Do you want to draw a card for %1?").arg(nameOf(ctx.spell));
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList mayKeys;
            if (!ctx.ask(may, mayKeys)) {
                result = {}; // the resolver reports the question and plans again with the answer
                return false;
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                skip = true; // declined: this player draws nothing, no step
                return true;
            }
        }
        // DRAW-UPTO: `Upto$ True` lets the drawer pick 0..NumCards; one who picks 0 draws nothing (no step, nothing
        // remembered).
        if (askHowMany && upto) {
            PromptSpec howMany;
            howMany.kind = PromptSpec::PickMode;
            howMany.min = 1;
            howMany.max = 1;
            howMany.responderId = p->getPlayerId();
            howMany.text = QStringLiteral("Draw up to %1 cards for %2").arg(numCards).arg(nameOf(ctx.spell));
            for (int n = 0; n <= numCards; ++n) {
                howMany.options.append({QString::number(n), QString::number(n)});
            }
            QStringList howKeys;
            if (!ctx.ask(howMany, howKeys)) {
                result = {};
                return false;
            }
            bool howOk = false;
            const int picked = howKeys.value(0).toInt(&howOk);
            if (!howOk || picked < 0 || picked > numCards) {
                result = st.refuse(QStringLiteral("the number chosen is not on offer; draw by hand"));
                return false;
            }
            amount = picked;
            skip = picked == 0; // draws nothing: no step, nothing to undo
        }
        return true;
    }

    static QString planDraw(const rules::ScriptAbility &link,
                            const EffectPlanContext &ctx,
                            EffectPlan &out,
                            const QList<Server_Player *> &candidates)
    {
        int numCards = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("NumCards"), ctx, &numCards, QStringLiteral("1"))) {
            return QStringLiteral("this spell has no draw amount the server can work out; resolve it by hand");
        }
        numCards = qMax(0, numCards); // "A minus B" below zero draws nothing
        DrawState st(link, ctx);
        QList<Drawer> drawers;
        bool anyBody = false;
        // Drawer by drawer: its "may draw", its "how many", then its replacements' questions.
        // RememberDrawn$ keeps the order a re-plan replays by position: every "may draw", then every "how many", then
        // the replacements' questions. Any other draw asks drawer by drawer.
        QList<int> amounts(candidates.size(), numCards);
        QList<bool> skips(candidates.size(), false);
        if (st.remember) {
            for (qsizetype i = 0; i < candidates.size(); ++i) {
                QString stop;
                if (!askDrawer(st, candidates.at(i), numCards, amounts[i], skips[i], stop, true, false)) {
                    return stop;
                }
            }
            for (qsizetype i = 0; i < candidates.size(); ++i) {
                if (skips.at(i)) {
                    continue;
                }
                QString stop;
                if (!askDrawer(st, candidates.at(i), numCards, amounts[i], skips[i], stop, false, true)) {
                    return stop;
                }
            }
        }
        for (qsizetype i = 0; i < candidates.size(); ++i) {
            Server_Player *p = candidates.at(i);
            if (!st.remember) {
                QString stop;
                if (!askDrawer(st, p, numCards, amounts[i], skips[i], stop)) {
                    return stop;
                }
            }
            const int amount = amounts.at(i);
            if (skips.at(i)) {
                continue;
            }
            effectsupport::DrawCheckContext check = st.checkFor(p);
            check.isCycling = ctx.spell && ctx.spell->isOfferedTrigger() &&
                              ctx.spell->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
                              ctx.spell->getOfferedTriggerSvar().trimmed() == effecthandlers::kCyclingDrawSvar;
            const effectsupport::DrawReplacementPlan drawPlan = effectsupport::planDrawReplacement(
                ctx.game, *ctx.library, p, amount, check, effectsupport::DrawBodies::Allow);
            if (drawPlan.refusedBy) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                       drawPlan.gapApi, drawPlan.refusalReason, QStringLiteral("resolve"));
                return drawPlan.refusalReason;
            }
            st.beginDrawer();
            Drawer drawer;
            drawer.who = p;
            drawer.draws = drawPlan.draws;
            drawer.loseLife = drawPlan.loseLife;
            if (drawPlan.outcomes.isEmpty()) {
                if (st.remember && drawPlan.draws > 0 && st.topUnknown(p)) {
                    return st.refuse(QStringLiteral("a draw replacement changed a library earlier in this effect; "
                                                    "draw by hand"));
                }
                if (st.remember) {
                    st.rememberDrawn(p, drawPlan.draws);
                }
                st.noteDrawn(p, drawPlan.draws);
            } else {
                anyBody = true;
                drawer.plain = false;
                bool pending = false;
                if (const QString reason = planReplaced(st, drawer, drawPlan, pending); !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {}; // the resolver reports the question and plans again with the answer
                }
            }
            if (const QString reason = st.endDrawer(); !reason.isEmpty()) {
                return reason;
            }
            drawers.append(drawer);
        }
        if (st.remember) {
            ctx.remembered->produced = true; // "nobody drew" still remembers an empty set
        }
        if (!anyBody && !st.remember) {
            // A plain draw is the resolver's own step, so a late amount or guard applies to it.
            for (const Drawer &drawer : drawers) {
                resolvearms::Step drawStep{resolvearms::Step::Draw, {drawer.who}, drawer.draws};
                drawStep.reveal = st.reveal;
                out.steps.append(drawStep);
                if (drawer.loseLife > 0) {
                    resolvearms::Step lossStep{resolvearms::Step::Life, {drawer.who}, -drawer.loseLife};
                    lossStep.noLossCause = true;
                    out.steps.append(lossStep);
                }
            }
            return {};
        }
        for (const Drawer &drawer : drawers) {
            if (drawer.plain) {
                st.noteEffectDraw(drawer.who, drawer.draws);
                out.effects.append(std::make_shared<RememberedDrawEffect>(QList<Server_Player *>{drawer.who},
                                                                          QList<int>{drawer.draws},
                                                                          QList<int>{drawer.loseLife}, st.reveal));
                continue;
            }
            out.effects.append(drawer.effects);
            if (drawer.loseLife > 0) {
                out.effects.append(std::make_shared<RememberedDrawEffect>(
                    QList<Server_Player *>{drawer.who}, QList<int>{0}, QList<int>{drawer.loseLife}, st.reveal));
            }
        }
        return {};
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDrawHandler()
{
    return std::make_shared<DrawHandler>();
}

bool effecthandlers::drawNeedsHandlerInBody(const rules::ScriptAbility &link)
{
    return link.has(QStringLiteral("RememberDrawn")) || drawsAbstainers(link);
}
