#include "replacement_body.h"

#include "../server_card.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"

#include <QSet>
#include <libcockatrice/rules/card_script.h>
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
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
        if (!handler || !handler->handles(link)) {
            return refuse(request, link.api,
                          QStringLiteral("%1 can't run inside a replacement body; resolve it by hand").arg(link.api));
        }
        if (link.api == QLatin1String("Dig") && (request.libraryChangedBefore || request.libraryTouchedLater)) {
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

} // namespace effecthandlers
