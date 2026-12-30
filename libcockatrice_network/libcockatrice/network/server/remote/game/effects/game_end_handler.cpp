// LosesGame, WinsGame, GameDrawn and Poison: the resolve side (game end and poison). The support side is
// libcockatrice/rules/effects/life_end.cpp.
//
// LosesGame and WinsGame never end the game and never concede anyone by themselves. They post a GAME_END_EFFECT notice
// and offer a concede: each player who loses (LosesGame: the named players; WinsGame: everyone else still in the game)
// answers one yes/no question, and only a "yes" concedes them, once the resolve is over. Declining leaves the game as
// it is, except for a loss the card makes mandatory (EffectPlanContext::mandatoryGameLoss: the player is conceded
// without being asked). Nothing here can be undone, since a concede is the player's own act (they can unconcede).
// Poison changes the player's poison counter and undoes exactly that change. SetLife and the life exchanges are
// effects/life_handler.cpp; Draw is effects/draw_handler.cpp.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_life_statics.h"
#include "../server_lost_abilities.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "life_replace.h"
#include "replacement_body.h"

#include <QMutexLocker>
#include <QSet>
#include <QTimer>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("GameEnd");

/// t8-832: an Effect's "the next time you would lose the game, instead ..." body is used up once it ran. Undo puts the
/// Effect back.
class RetireGameLossEffect : public PlannedEffect
{
public:
    RetireGameLossEffect(Server_Game *_game, int _effectId) : game(_game), effectId(_effectId)
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep step;
        if (effectsupport::retireEffectStatic(game, effectId, step)) {
            undoSteps.append(step);
        }
    }

private:
    Server_Game *game;
    int effectId;
};

/// Posts the notice for every affected player and concedes those who accepted, after the current command finishes.
class GameEndEffect : public PlannedEffect
{
public:
    GameEndEffect(Server_Game *_game, QString _source, QString _reason, QList<int> _affected, QList<int> _concede)
        : game(_game), source(std::move(_source)), reason(std::move(_reason)), affected(std::move(_affected)),
          concede(std::move(_concede))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        for (int id : affected) {
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::GAME_END_EFFECT);
            notice.set_card_name(source.toStdString());
            notice.set_reason(reason.toStdString());
            ges.enqueueGameEvent(notice, id);
        }
        if (concede.isEmpty()) {
            return;
        }
        // The resolver still holds the spell and its caster, so a concede (which clears the player's zones) waits until
        // the command is over.
        Server_Game *g = game;
        const QList<int> ids = concede;
        QTimer::singleShot(0, g, [g, ids]() {
            // Runs outside the command, so take the game lock the command handlers hold.
            QMutexLocker locker(&g->gameMutex);
            for (int id : ids) {
                Server_Player *p = findLivePlayer(g, id);
                if (!p || !g->getGameStarted()) {
                    continue;
                }
                Command_Concede cmd;
                ResponseContainer rc(0);
                GameEventStorage conceding;
                p->cmdConcede(cmd, rc, conceding);
                conceding.sendToGame(g);
            }
        });
    }

private:
    Server_Game *game;
    QString source;
    QString reason;
    QList<int> affected;
    QList<int> concede;
};

/// Poison: adds (or with a negative amount removes) poison counters. Undo needs the counter to be as the effect left
/// it.
class PoisonEffect : public PlannedEffect
{
public:
    PoisonEffect(QList<Server_Player *> _players, QList<int> _amounts)
        : players(std::move(_players)), amounts(std::move(_amounts))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            Server_Player *p = players.at(i);
            const int amount = amounts.value(i);
            if (amount == 0) {
                continue;
            }
            const int id = p->getPoisonCounterId();
            const Server_Counter *counter = p->getCounters().value(id, nullptr);
            if (!counter) {
                continue;
            }
            const int before = counter->getCount();
            p->changeCounter(id, amount, ges);
            const Server_Counter *now = p->getCounters().value(id, nullptr);
            if (!now || now->getCount() == before) {
                continue;
            }
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = kFamily;
            step.playerId = p->getPlayerId();
            step.data.insert(QStringLiteral("counterId"), id);
            step.data.insert(QStringLiteral("delta"), now->getCount() - before);
            step.data.insert(QStringLiteral("after"), now->getCount());
            undoSteps.append(step);
            if (Server_Game *game = p->getGame()) {
                const int change = now->getCount() - before;
                if (change > 0) {
                    game->notePlayerCounterEvent(p->getPlayerId(), QStringLiteral("poison"), change);
                } else {
                    game->notePlayerCountersRemoved(p->getPlayerId(), QStringLiteral("poison"), -change);
                }
            }
        }
    }

private:
    QList<Server_Player *> players;
    QList<int> amounts; ///< parallel to players: after any player-counter replacement
};

class GameEndHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("LosesGame"), QStringLiteral("WinsGame"), QStringLiteral("GameDrawn"),
                QStringLiteral("Poison")};
    }

    bool multipleTargets() const override
    {
        return true; // plan() refuses a second target itself, with its own message
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("GameDrawn")) {
            // The game is drawn: like WinsGame it never ends the game itself. Every player gets the notice and
            // nothing changes, so there is nothing to undo.
            QList<int> everyone;
            for (const Server_Player *p : ctx.players) {
                everyone.append(p->getPlayerId());
            }
            const Server_Card *sourceCard = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            out.effects.append(std::make_shared<GameEndEffect>(ctx.game, sourceCard ? nameOf(sourceCard) : link.api,
                                                               QStringLiteral("draws"), everyone, QList<int>()));
            return {};
        }
        QList<Server_Player *> affected;
        if (const QString why = effecthandlers::singleTargetPlayers(link, ctx, affected); !why.isEmpty()) {
            return why;
        }
        if (affected.isEmpty()) {
            return {}; // nobody to act on
        }
        const QString api = link.api;
        if (api == QLatin1String("LosesGame") || api == QLatin1String("WinsGame")) {
            return planGameEnd(link, ctx, out, affected, api == QLatin1String("WinsGame"));
        }
        int amount = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &amount)) {
            return QStringLiteral("%1 has an amount the server can't work out; resolve it by hand").arg(api);
        }
        for (const Server_Player *p : affected) {
            if (p->getPoisonCounterId() == -1) {
                return QStringLiteral("%1 has no poison counter").arg(p->getPlayerName());
            }
        }
        {
            // Poison counters put on a player go through the player-counter replacements (CR 122.6); removal doesn't.
            QList<int> amounts;
            for (const Server_Player *p : amount > 0 && ctx.library ? affected : decltype(affected)()) {
                if (const Server_Card *replacer =
                        effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                      effectsupport::CounterPlacement::onPlayer(
                                                          p, QStringLiteral("poison"), ctx.caster, ctx.spell))) {
                    return QStringLiteral("%1 changes how counters are put on players; resolve it by hand")
                        .arg(nameOf(replacer));
                }
            }
            for (const Server_Player *p : affected) {
                int landed = amount;
                if (amount > 0 && ctx.library) {
                    const Server_Counter *counter = p->getCounters().value(p->getPoisonCounterId(), nullptr);
                    landed = effectsupport::replacedPlayerCounterCount(
                        *ctx.library, ctx.players, p,
                        rules::playerCounterName(counter ? counter->getName() : QStringLiteral("Poison")), amount,
                        ctx.caster);
                }
                amounts.append(landed);
            }
            out.effects.append(std::make_shared<PoisonEffect>(affected, amounts));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        const Server_Counter *counter =
            p ? p->getCounters().value(step.data.value(QStringLiteral("counterId")).toInt(), nullptr) : nullptr;
        if (!counter) {
            return QStringLiteral("the poison counter is gone");
        }
        if (counter->getCount() != step.data.value(QStringLiteral("after")).toInt()) {
            return QStringLiteral("the poison counters have changed since the resolve");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (Server_Player *p = findLivePlayer(game, step.playerId)) {
            p->changeCounter(step.data.value(QStringLiteral("counterId")).toInt(),
                             -step.data.value(QStringLiteral("delta")).toInt(), ges);
        }
    }

private:
    static QString planGameEnd(const rules::ScriptAbility &link,
                               const EffectPlanContext &ctx,
                               EffectPlan &out,
                               const QList<Server_Player *> &affected,
                               bool wins)
    {
        // S5c: a GameWin shield stops that player from winning: the win does nothing for them. With no winner left
        // there is no notice and no concede offer.
        QList<Server_Player *> winners = affected;
        if (wins) {
            winners.removeIf([&](Server_Player *p) { return ctx.game->gameEndShielded(p, {}, true); });
            if (winners.isEmpty()) {
                return {};
            }
        }
        // Who may be offered a concede: the players who lose.
        QList<Server_Player *> losers;
        if (wins) {
            for (Server_Player *p : ctx.players) {
                if (!winners.contains(p)) {
                    losers.append(p);
                }
            }
            // S5c: a `GameLoss | Layer$ CantHappen` line keeps its player in the game, so they are not asked to
            // concede for another player's win. A held "would lose" body does not stop an opponent from winning
            // (CR 104.1 / 104.2b).
            losers.removeIf([&](Server_Player *p) { return ctx.game->gameEndShielded(p, {}, false); });
        } else {
            // Every way a player loses goes through the loss point: shields, held "would lose" bodies and the
            // can't-tell fallback all come from it.
            for (Server_Player *p : winners) {
                const Server_Game::LossPlan loss =
                    ctx.game->planPlayerWouldLose(p, Server_Game::GameLossReason::SpellEffect, &ctx);
                if (loss.outcome == Server_Game::LossOutcome::Shielded) {
                    continue;
                }
                if (loss.outcome == Server_Game::LossOutcome::Replaced) {
                    if (loss.retireEffectId >= 0) {
                        out.effects.append(std::make_shared<RetireGameLossEffect>(ctx.game, loss.retireEffectId));
                    }
                    out.effects.append(loss.effects);
                    continue;
                }
                if (loss.outcome == Server_Game::LossOutcome::Unknown) {
                    if (loss.unknownNotice) {
                        out.effects.append(loss.unknownNotice);
                    }
                    continue;
                }
                losers.append(p);
            }
            if (losers.isEmpty()) {
                return {};
            }
        }
        QList<Server_Player *> notified;
        if (wins) {
            notified = winners;
        } else {
            notified = losers;
            if (notified.isEmpty()) {
                return {}; // nobody loses: nothing happens
            }
        }
        const Server_Card *sourceCard = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
        const QString source = sourceCard ? nameOf(sourceCard) : link.api;
        QList<int> concede;
        for (Server_Player *p : losers) {
            if (!wins && ctx.mandatoryGameLoss) {
                concede.append(p->getPlayerId()); // the card allows no declining
                continue;
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::Confirm;
            prompt.responderId = p->getPlayerId();
            prompt.text =
                wins
                    ? QStringLiteral("%1 says %2 wins the game. Concede?").arg(source, winners.first()->getPlayerName())
                    : QStringLiteral("%1 says you lose the game. Concede?").arg(source);
            prompt.options = {{QStringLiteral("yes"), QStringLiteral("Concede")},
                              {QStringLiteral("no"), QStringLiteral("Keep playing")}};
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            if (keys.value(0) == QLatin1String("yes")) {
                concede.append(p->getPlayerId());
            }
        }
        QList<int> notifiedIds;
        for (const Server_Player *p : notified) {
            notifiedIds.append(p->getPlayerId());
        }
        out.effects.append(std::make_shared<GameEndEffect>(
            ctx.game, source, wins ? QStringLiteral("wins") : QStringLiteral("loses"), notifiedIds, concede));
        return {};
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeGameEndHandler()
{
    return std::make_shared<GameEndHandler>();
}
