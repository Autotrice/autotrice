#include "replacement_body.h"

#include "../effect_support.h"
#include "../server_card.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"

#include <QSet>
#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>

namespace effecthandlers
{

namespace
{

/// Runs a body effect between two cache invalidations: the scope planning used must not outlive the board change.
class BodyEffect : public PlannedEffect
{
public:
    BodyEffect(Server_Game *_game, std::shared_ptr<PlannedEffect> _inner) : game(_game), inner(std::move(_inner))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        serverrules::invalidateActiveEvalCache(game);
        inner->execute(ges, undoSteps);
        serverrules::invalidateActiveEvalCache(game);
    }
    void finish() override
    {
        inner->finish();
    }

private:
    Server_Game *game;
    std::shared_ptr<PlannedEffect> inner;
};

QString refuse(const ReplacementBodyRequest &request, const QString &api, const QString &reason)
{
    gaplog::recordGap(request.outer.game, QStringLiteral("refused:resolve"), nameOf(request.source), {}, api, reason,
                      QStringLiteral("resolve"));
    return reason;
}

} // namespace

QString planReplacementBody(const ReplacementBodyRequest &request, QList<std::shared_ptr<PlannedEffect>> &out)
{
    const EffectPlanContext &outer = request.outer;
    if (!request.spec.runChain || !request.source || !request.controller) {
        return refuse(request, {}, QStringLiteral("this replacement has no body the server can plan"));
    }
    if (request.enforceAllowList && !request.spec.bodySupported(request.face)) {
        return refuse(request, request.spec.runChain->body.api,
                      QStringLiteral("this replacement's body is not automated; resolve it by hand"));
    }

    // A fresh context: copying the outer one and patching it would let any field added later leak through.
    RememberedCards remembered;
    EffectPlanContext ctx;
    ctx.game = outer.game;
    ctx.library = outer.library;
    ctx.players = outer.players;
    ctx.ask = outer.ask;
    ctx.askRevealingDraw = outer.askRevealingDraw;
    ctx.tokensPlanned = outer.tokensPlanned;
    ctx.plannedTokenFacts = outer.plannedTokenFacts;
    ctx.isLeaving = outer.isLeaving;
    ctx.markLeaving = outer.markLeaving;
    ctx.isDamaged = outer.isDamaged;
    ctx.markDamaged = outer.markDamaged;
    ctx.plannedDrawn = outer.plannedDrawn;
    ctx.readLibraryCards = outer.readLibraryCards;
    ctx.caster = request.controller;
    ctx.spell = request.source;
    ctx.sourcePermanent = request.source;
    ctx.svars = &request.face.svars;
    ctx.remembered = &remembered;
    Server_Player *const controller = request.controller;
    Server_Player *const replaced = request.replacedPlayer;
    const QList<Server_Player *> players = outer.players;
    ctx.definedPlayers = [controller, replaced, players](const QString &defined) {
        QList<Server_Player *> result;
        if (defined == QLatin1String("You")) {
            result.append(controller);
        } else if (defined == QLatin1String("ReplacedPlayer")) {
            if (replaced) {
                result.append(replaced);
            }
        } else if (defined == QLatin1String("Opponent")) {
            for (Server_Player *p : players) {
                if (p != controller) {
                    result.append(p);
                }
            }
        } else if (defined == QLatin1String("Player")) {
            result = players;
        }
        return result; // anything else names nobody, so the link refuses
    };
    // The question that was not answered yet stops the chain: later links would ask out of order.
    bool pending = false;
    if (outer.ask) {
        const auto askOuter = outer.ask;
        ctx.ask = [&pending, askOuter](const PromptSpec &spec, QStringList &keys) {
            const bool answered = !pending && askOuter(spec, keys);
            pending = pending || !answered;
            return answered;
        };
    }

    QList<std::shared_ptr<PlannedEffect>> planned;
    QSet<QString> seen;
    rules::ScriptAbility link = request.spec.runChain->body;
    for (int count = 1; !pending; ++count) {
        if (!link.isValid() || link.kind != QLatin1String("DB")) {
            return refuse(request, link.api, QStringLiteral("this replacement's body is not a plain effect chain"));
        }
        if (count > kMaxReplacementBodyLinks) {
            return refuse(request, link.api,
                          QStringLiteral("this replacement's body has more than %1 links; resolve it by hand")
                              .arg(kMaxReplacementBodyLinks));
        }
        if (link.has(QStringLiteral("ValidTgts"))) {
            return refuse(
                request, link.api,
                QStringLiteral("%1 in a replacement body can't choose a target; resolve it by hand").arg(link.api));
        }
        if (link.api == QLatin1String("GenericChoice")) {
            // C1-8: the controller picks one branch (a PickMode prompt of the branch descriptions); only that branch
            // is planned. Nothing has changed on the board yet, so an unanswered or cancelled prompt needs no cleanup.
            const QStringList names = link.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = request.controller->getPlayerId();
            prompt.text = link.param(QStringLiteral("ChoicePrompt"),
                                     QStringLiteral("Choose one for %1").arg(nameOf(request.source)));
            for (const QString &raw : names) {
                const QString key = raw.trimmed();
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(request.face.svars.value(key));
                if (!branch.isValid() || branch.kind != QLatin1String("DB")) {
                    return refuse(request, link.api,
                                  QStringLiteral("this replacement's choices can't be read; resolve it by hand"));
                }
                prompt.options.append({key, branch.param(QStringLiteral("SpellDescription"), key)});
            }
            if (prompt.options.size() < 2 || !ctx.ask) {
                return refuse(request, link.api,
                              QStringLiteral("this replacement's choices can't be read; resolve it by hand"));
            }
            prompt.min = 1;
            prompt.max = 1;
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                break; // the resolver reports the question; this plan is redone with the answer
            }
            const auto offered = [&](const QString &key) {
                return std::any_of(prompt.options.begin(), prompt.options.end(),
                                   [&](const PromptOption &o) { return o.key == key; });
            };
            if (keys.size() != 1 || !offered(keys.first())) {
                return refuse(request, link.api, QStringLiteral("that choice isn't one of this replacement's"));
            }
            const QString chosen = keys.first();
            if (seen.contains(chosen)) {
                return refuse(request, link.api, QStringLiteral("this replacement's body loops; resolve it by hand"));
            }
            seen.insert(chosen);
            link = rules::ScriptAbility::parse(request.face.svars.value(chosen));
            continue;
        }
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
        if (!handler || !handler->handles(link)) {
            return refuse(request, link.api,
                          QStringLiteral("%1 can't run inside a replacement body; resolve it by hand").arg(link.api));
        }
        if ((link.api == QLatin1String("Dig") || link.api == QLatin1String("DigUntil")) &&
            (request.libraryChangedBefore || request.libraryTouchedLater)) {
            return refuse(request, link.api,
                          QStringLiteral("%1 would look at a library another part of this resolve also changes; "
                                         "resolve it by hand")
                              .arg(link.api));
        }
        EffectPlan plan;
        const QString reason = handler->plan(link, ctx, plan);
        if (!reason.isEmpty()) {
            return refuse(request, link.api, reason);
        }
        if (plan.placesSpell) {
            return refuse(request, link.api,
                          QStringLiteral("%1 would move the replacing permanent; resolve it by hand").arg(link.api));
        }
        for (const auto &effect : plan.effects) {
            planned.append(std::make_shared<BodyEffect>(outer.game, effect));
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            break;
        }
        if (seen.contains(next)) {
            return refuse(request, link.api, QStringLiteral("this replacement's body loops; resolve it by hand"));
        }
        seen.insert(next);
        link = rules::ScriptAbility::parse(request.face.svars.value(next));
    }
    out = planned;
    return {};
}

QString planDrawOutcomes(const EffectPlanContext &ctx,
                         Server_Player *drawer,
                         const effectsupport::DrawReplacementPlan &plan,
                         const std::function<std::shared_ptr<PlannedEffect>(Server_Player *who, int amount)> &makeDraw,
                         QList<std::shared_ptr<PlannedEffect>> &out)
{
    const auto refuseDraw = [&](const QString &name, const QString &reason) {
        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), name, {}, QStringLiteral("Draw"), reason,
                          QStringLiteral("resolve"));
        return reason;
    };
    const auto playerNamed = [&](const Server_Player *wanted) -> Server_Player * {
        for (Server_Player *candidate : ctx.players) {
            if (candidate == wanted) {
                return candidate;
            }
        }
        return nullptr;
    };
    QList<std::shared_ptr<PlannedEffect>> planned;
    // C1-10: a Dig body reads the real top of the library, so it is only allowed when nothing else (another link of the
    // resolve, or an outcome before or after it in this plan) draws from or changes a library.
    bool libraryUsed = ctx.libraryChangedBefore;
    for (qsizetype index = 0; index < plan.outcomes.size(); ++index) {
        const effectsupport::DrawOutcome &outcome = plan.outcomes.at(index);
        if (!outcome.body) {
            libraryUsed = libraryUsed || outcome.draws > 0;
            Server_Player *who = outcome.drawer ? playerNamed(outcome.drawer) : drawer;
            if (!who) {
                return refuseDraw({}, QStringLiteral("this draw is replaced by a player the server can't find; "
                                                     "draw by hand"));
            }
            if (outcome.draws > 0) {
                planned.append(makeDraw(who, outcome.draws));
            }
            continue;
        }
        Server_Card *bodyCard = const_cast<Server_Card *>(outcome.body);
        Server_Player *bodyController = playerNamed(outcome.bodyController);
        const rules::CardFace *bodyFace = ctx.library ? serverrules::faceOf(*ctx.library, bodyCard) : nullptr;
        if (!bodyController || !bodyFace || outcome.lineIndex < 0 ||
            outcome.lineIndex >= bodyFace->replacements.size()) {
            return refuseDraw(nameOf(bodyCard),
                              QStringLiteral("%1 may change this draw; draw by hand").arg(nameOf(bodyCard)));
        }
        if (outcome.optional) {
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.responderId = bodyController->getPlayerId();
            may.text = QStringLiteral("Apply %1 to this draw instead of drawing normally?").arg(nameOf(bodyCard));
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList mayKeys;
            if (!ctx.ask || !ctx.ask(may, mayKeys)) {
                out.append(planned);
                return {}; // the resolver reports the question
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                planned.append(makeDraw(drawer, std::max(1, outcome.replacedDraws)));
                libraryUsed = true;
                continue;
            }
        }
        const rules::ReplacementSpec bodySpec =
            rules::cachedReplacementSpec(*bodyFace, bodyFace->replacements.at(outcome.lineIndex));
        ReplacementBodyRequest request{ctx, bodyCard, bodyController, drawer, *bodyFace, bodySpec};
        request.enforceAllowList = false; // planDrawReplacement already checked the body against the allow-list
        request.libraryChangedBefore = libraryUsed;
        request.libraryTouchedLater = ctx.libraryTouchedLater || index + 1 < plan.outcomes.size();
        libraryUsed = true; // whatever the body does to a library, a later outcome can't plan from the real top
        QList<std::shared_ptr<PlannedEffect>> bodyEffects;
        if (const QString reason = planReplacementBody(request, bodyEffects); !reason.isEmpty()) {
            return reason; // planReplacementBody recorded the gap
        }
        planned.append(bodyEffects);
    }
    out.append(planned);
    return {};
}

} // namespace effecthandlers
