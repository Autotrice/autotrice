// RestartGame (CR 727): the resolve side. The support side is libcockatrice/rules/effects/restart_game.cpp.
//
// The effect never touches the board. Plan names the cards that stay (the non-Aura permanent cards exiled with the
// source that still sit in exile) by identity; execute logs the restart and asks the game for it with
// Server_Game::requestRestart. The game runs the restart once the command is over and the stack is empty
// (runPendingRestart), so the resolver never walks cards the restart deletes. Undo drops a request that has not run.
// The SubAbility (the return from exile) is not run: the kept cards enter the new game, and running it in the old
// one would trip that game's replacement effects (CR 727.1 clears it first). The plan ends the chain instead.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_restart.h"
#include "../server_rules_support.h"
#include "exiled_with.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("RestartGame");

class RestartGameEffect : public PlannedEffect
{
public:
    RestartGameEffect(Server_Game *_game, RestartRequest _request, QString _source, QList<int> _everyone)
        : game(_game), request(std::move(_request)), source(std::move(_source)), everyone(std::move(_everyone))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // A game-log line only: no client banner and no state field (Dan's decision for t8-809).
        for (int id : everyone) {
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::GAME_END_EFFECT);
            notice.set_card_name(source.toStdString());
            notice.set_reason("restarts the game");
            ges.enqueueGameEvent(notice, id);
        }
        game->requestRestart(request);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = request.activatorId;
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    RestartRequest request;
    QString source;
    QList<int> everyone;
};

class RestartGameHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("RestartGame")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.game || !ctx.caster || !ctx.library || !ctx.spell) {
            return QStringLiteral("the game can't be restarted from here; restart it by hand");
        }
        QSet<const Server_Card *> exiledWithSource;
        if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource, true);
            !reason.isEmpty()) {
            return reason;
        }
        RestartRequest request;
        request.activatorId = ctx.caster->getPlayerId();
        for (const Server_Player *owner : ctx.players) {
            const Server_CardZone *exile = owner->getZones().value(ZoneNames::EXILE, nullptr);
            for (const Server_Card *card : exile ? exile->getCards() : QList<Server_Card *>()) {
                if (!exiledWithSource.contains(card)) {
                    continue;
                }
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, owner == ctx.caster);
                if (!facts.typesKnown) {
                    return QStringLiteral("what a card exiled with this is can't be told; restart by hand");
                }
                static const QStringList permanentTypes = {"Artifact", "Creature",     "Enchantment",
                                                           "Land",     "Planeswalker", "Battle"};
                bool permanent = false;
                for (const QString &type : permanentTypes) {
                    permanent = permanent || facts.types.contains(type);
                }
                if (!permanent || facts.types.contains(QStringLiteral("Aura"))) {
                    continue; // an Aura or a non-permanent card goes back to its library with the rest
                }
                request.keep.append(RestartKeep{owner->getPlayerId(), card->getCardRef()});
            }
        }
        QList<int> everyone;
        for (const Server_Player *p : ctx.players) {
            everyone.append(p->getPlayerId());
        }
        const Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
        out.effects.append(std::make_shared<RestartGameEffect>(ctx.game, request, source->getName(), everyone));
        out.endsChain = true; // the return from exile is the restart's keep list: it never runs in the old game
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &) const override
    {
        // Once the restart has run the history is gone, so a record that still names it is always before the restart.
        return game->hasPendingRestart() ? QString() : QStringLiteral("the game has already restarted");
    }

    void undo(Server_Game *game, const ResolveUndoStep &, GameEventStorage &) const override
    {
        game->cancelRestart();
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeRestartGameHandler()
{
    return std::make_shared<RestartGameHandler>();
}
