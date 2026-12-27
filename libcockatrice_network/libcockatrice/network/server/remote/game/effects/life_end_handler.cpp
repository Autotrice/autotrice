// LosesGame, WinsGame, SetLife and Poison: the resolve side. The support side is
// libcockatrice/rules/effects/life_end.cpp.
//
// LosesGame and WinsGame never end the game and never concede anyone by themselves. They post a GAME_END_EFFECT notice
// and offer a concede: each player who loses (LosesGame: the named players; WinsGame: everyone else still in the game)
// answers one yes/no question, and only a "yes" concedes them, once the resolve is over. Declining leaves the game as
// it is, except for a loss the card makes mandatory (EffectPlanContext::mandatoryGameLoss: the player is conceded
// without being asked). Nothing here can be undone, since a concede is the player's own act (they can unconcede).
// SetLife and Poison change the player's life or poison counter and undo exactly that change.
//
// Draw is resolved here for every form: a plain draw is the resolver's own Draw step (late amounts, guards and the undo
// are the resolver's); RememberDrawn$ and replaced draws are planned effects that draw like any draw.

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
#include "library_ledger.h"
#include "life_replace.h"
#include "replacement_body.h"

#include <QMutexLocker>
#include <QRegularExpression>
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

const QString kFamily = QStringLiteral("LifeEnd");

/// Whether a replacement line's ValidPlayer$ could name @p player, for a line held by @p holder. Anything not plainly
/// "You" or "Opponent" (or no ValidPlayer$ at all) could, so it counts.
bool lineCouldNameLifePlayer(const rules::ScriptAbility &line, const Server_Player *holder, const Server_Player *player)
{
    QString valid = line.param(QStringLiteral("ValidPlayer")).trimmed();
    if (valid.startsWith(QLatin1String("Player."))) {
        valid = valid.mid(7);
    }
    if (valid == QLatin1String("You")) {
        return holder == player;
    }
    if (valid == QLatin1String("Opponent")) {
        return holder != player;
    }
    return true;
}

/// A face-up permanent (or an effect) whose replacement line about life gained (@p gain) or lost could apply to
/// @p player and that the server can't apply: setting or exchanging life is a gain or a loss (CR 119.5, 701.12), so
/// the step is left to the players. Null when nothing like that is in play (or the script library is missing).
const Server_Card *lifeReplacer(const EffectPlanContext &ctx, const Server_Player *player, bool gain)
{
    if (!ctx.library) {
        return nullptr;
    }
    const int events = gain ? rules::ReplacementSpec::LifeGainEvent : rules::ReplacementSpec::LifeLossEvent;
    const auto unreadable = [&](const rules::CardFace &face, const rules::ScriptAbility &line) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        return spec.kind == rules::ReplacementSpec::Unsupported && (spec.events & events);
    };
    for (Server_Player *holder : ctx.players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            const rules::CardFace *face =
                permanent->getFaceDown() ? nullptr : serverrules::faceOf(*ctx.library, permanent);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (unreadable(*face, line) && lineCouldNameLifePlayer(line, holder, player)) {
                    return permanent;
                }
            }
        }
    }
    if (!ctx.players.isEmpty() && ctx.players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(ctx.players.first()->getGame(), *ctx.library)) {
            for (const rules::ScriptAbility &line : source.lines) {
                if (unreadable(*source.face, line) && lineCouldNameLifePlayer(line, source.controller, player)) {
                    return source.card;
                }
            }
        }
    }
    return nullptr;
}

/// S5c: true when a `GameLoss | Layer$ CantHappen` line shields @p player from losing the game for @p reason (empty
/// when the caller can't tell), or, with @p win, a `GameWin` line stops them from winning. Reads the battlefield
/// permanents and the resolved Effects, like the other gates.
bool gameEndShielded(const EffectPlanContext &ctx, const Server_Player *player, const QString &reason, bool win)
{
    if (!ctx.library || !player) {
        return false;
    }
    const auto shields = [&](const rules::CardFace &face, const rules::ScriptAbility &line, const Server_Player *holder,
                             const Server_Card *source) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        const rules::ReplacementSpec::GameEndShield &shield = win ? spec.gameWin : spec.gameLoss;
        if (!shield.shields(player->getPlayerId(), holder ? holder->getPlayerId() : -1, reason)) {
            return false;
        }
        if (!shield.condition.conditional) {
            return true;
        }
        // A gate (`IsPresent$ Planeswalker.Gideon+YouCtrl`) is measured from the holder's board; an unreadable one
        // does not shield.
        return effectsupport::lifeReplacementCondition(shield.condition, face, ctx.players, holder, source,
                                                       *ctx.library) == rules::Match::Yes;
    };
    for (Server_Player *holder : ctx.players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(*ctx.library, permanent);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (shields(*face, line, holder, permanent)) {
                    return true;
                }
            }
        }
    }
    if (ctx.game) {
        // An Animate-granted shield (The Book of Exalted Deeds): the permanent's controller can't lose and their
        // opponents can't win while the buff, which ends when the permanent leaves the battlefield, lasts.
        for (const EndOfTurnBuff &buff : ctx.game->getEotBuffs()) {
            if (!buff.cantLoseShield || buff.targetCardId < 0 || buff.targetPlayerId < 0 ||
                buff.keptOnZoneChanges >= 0 || (buff.targetPlayerId == player->getPlayerId()) == win) {
                continue;
            }
            // The permanent must still be on the battlefield and phased in (CR 702.26b), and the grant must outlast
            // any later ability-removal effect (CR 613.1f, 613.7).
            const Server_Card *holder = nullptr;
            for (const Server_Player *candidate : ctx.players) {
                if (candidate->getPlayerId() != buff.targetPlayerId) {
                    continue;
                }
                const Server_CardZone *table = candidate->getZones().value(ZoneNames::TABLE);
                for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                    if (card->getId() == buff.targetCardId) {
                        holder = card;
                        break;
                    }
                }
            }
            if (!holder || !serverrules::exists(holder) || holder->getFaceDown()) {
                continue;
            }
            const AbilityLoss loss = abilityLossOf(ctx.game, *ctx.library, holder);
            if (grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities) == GrantedSurvival::Survives) {
                return true;
            }
        }
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(ctx.game, *ctx.library)) {
            for (const rules::ScriptAbility &line : source.lines) {
                if (shields(*source.face, line, source.controller, source.card)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// The refusal for taking @p player from their life total to @p newTotal, or empty. The same total is no change.
QString lifeChangeRefusal(const EffectPlanContext &ctx, const Server_Player *player, int newTotal)
{
    const int delta = newTotal - player->getLifeTotal();
    if (delta == 0) {
        return {};
    }
    if (const Server_Card *replacer = lifeReplacer(ctx, player, delta > 0)) {
        return QStringLiteral("%1 changes how %2 %3 life; resolve it by hand")
            .arg(nameOf(replacer), player->getPlayerName(),
                 delta > 0 ? QStringLiteral("gains") : QStringLiteral("loses"));
    }
    return {};
}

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

/// SetLife Redistribute$: each player's life total becomes the one planned for them.
class RedistributeLifeEffect : public PlannedEffect
{
public:
    RedistributeLifeEffect(QList<Server_Player *> _players, QList<int> _totals, Server_Game *_game, int _causeId)
        : players(std::move(_players)), totals(std::move(_totals)), game(_game), causeId(_causeId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            Server_Player *p = players.at(i);
            const int before = p->getLifeTotal();
            const Server_Game::LifeLossCauseScope cause(game, causeId);
            mutators::changeLife(p, ges, totals.at(i) - before);
            const int delta = p->getLifeTotal() - before;
            if (delta != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Life;
                step.playerId = p->getPlayerId();
                step.lifeDelta = delta;
                undoSteps.append(step);
            }
        }
    }

private:
    QList<Server_Player *> players;
    QList<int> totals;
    Server_Game *game;
    int causeId; ///< ValidCause$: the controller of the spell or ability (-1: none)
};

/// SetLife: puts each player's life total at the amount. Undone by the resolver's own life step.
class SetLifeEffect : public PlannedEffect
{
public:
    SetLifeEffect(QList<Server_Player *> _players, int _amount, Server_Game *_game, int _causeId)
        : players(std::move(_players)), amount(_amount), game(_game), causeId(_causeId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (Server_Player *p : players) {
            const int before = p->getLifeTotal();
            const Server_Game::LifeLossCauseScope cause(game, causeId);
            mutators::changeLife(p, ges, amount - before);
            const int delta = p->getLifeTotal() - before;
            if (delta != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Life;
                step.playerId = p->getPlayerId();
                step.lifeDelta = delta;
                undoSteps.append(step);
            }
        }
    }

private:
    QList<Server_Player *> players;
    int amount;
    Server_Game *game;
    int causeId; ///< ValidCause$: the controller of the spell or ability (-1: none)
};

/// ExchangeLife: the two players swap life totals (CR 701.12). All or nothing: the totals are read when it runs, both
/// locks (a player who can't gain or can't lose life) are tested before anything changes, and equal totals do nothing.
class ExchangeLifeEffect : public PlannedEffect
{
public:
    ExchangeLifeEffect(Server_Player *_first, Server_Player *_second, Server_Game *_game, int _causeId)
        : first(_first), second(_second), game(_game), causeId(_causeId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const int a = first->getLifeTotal();
        const int b = second->getLifeTotal();
        if (a == b || first == second) {
            return;
        }
        auto allowed = [](const Server_Player *p, int delta) {
            return delta > 0 ? serverrules::canGainLife(p) : serverrules::canLoseLife(p);
        };
        if (!allowed(first, b - a) || !allowed(second, a - b)) {
            return; // a lock stops one of them: nothing is exchanged
        }
        for (Server_Player *p : {first, second}) {
            const int before = p->getLifeTotal();
            const Server_Game::LifeLossCauseScope cause(game, causeId);
            mutators::changeLife(p, ges, (p == first ? b : a) - before);
            const int delta = p->getLifeTotal() - before;
            if (delta != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Life;
                step.playerId = p->getPlayerId();
                step.lifeDelta = delta;
                undoSteps.append(step);
            }
        }
    }

private:
    Server_Player *first;
    Server_Player *second;
    Server_Game *game;
    int causeId; ///< ValidCause$: the controller of the spell or ability (-1: none)
};

/// ExchangeLifeVariant: one player's life total and the source permanent's power (or toughness) are exchanged (CR
/// 701.12). The life change is undone by the resolver's own life step; the P/T change by removing its buff.
class ExchangeLifeVariantEffect : public PlannedEffect
{
public:
    ExchangeLifeVariantEffect(Server_Game *_game,
                              Server_Player *_player,
                              Server_Card *_source,
                              const rules::CardScriptLibrary *_library,
                              bool _power,
                              int _plannedStat,
                              const QString &_sourceName,
                              Server_Player *_caster)
        : game(_game), player(_player), source(_source), library(_library), caster(_caster), power(_power),
          plannedStat(_plannedStat), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !player || !source || !player->hasLifeCounter()) {
            return;
        }
        Server_CardZone *zone = source->getZone();
        if (!zone || zone->getName() != ZoneNames::TABLE) {
            return; // the source left: nothing is exchanged
        }
        // The stat and the life total are read again when it runs: an earlier link may have changed either.
        int stat = plannedStat;
        if (library) {
            const Server_Player *controller = qobject_cast<Server_Player *>(zone->getPlayer());
            const rules::CardFacts facts = serverrules::factsOf(*library, source, controller && controller == caster);
            if (facts.powerKnown) {
                stat = power ? facts.power : facts.toughness;
            }
        }
        const int life = player->getLifeTotal();
        const int delta = stat - life;
        if (delta == 0) {
            return;
        }
        if (delta > 0 ? !serverrules::canGainLife(player) : !serverrules::canLoseLife(player)) {
            return; // a lock stops half of the exchange: nothing changes
        }
        ResolveUndoStep lifeStep;
        const Server_Game::LifeLossCauseScope cause(game, caster ? caster->getPlayerId() : -1);
        mutators::changeLife(player, ges, delta, &lifeStep);
        if (lifeStep.lifeDelta == 0) {
            return;
        }
        undoSteps.append(lifeStep);

        EndOfTurnBuff buff;
        buff.targetPlayerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        buff.targetCardId = source->getId();
        buff.sourceName = sourceName;
        buff.setsPT = true;
        buff.setsPower = power;
        buff.setsToughness = !power;
        buff.setPower = power ? life : 0;
        buff.setToughness = power ? 0 : life;
        buff.duration = serverrules::Duration::permanent();
        game->addEotBuffs({buff});
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = buff.targetPlayerId;
        step.cardId = buff.targetCardId;
        step.addedBuffs = {buff};
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    Server_Player *player;
    Server_Card *source;
    const rules::CardScriptLibrary *library;
    Server_Player *caster = nullptr;
    bool power;
    int plannedStat;
    QString sourceName;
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

class LifeEndHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("LosesGame"),    QStringLiteral("WinsGame"),
                QStringLiteral("GameDrawn"),    QStringLiteral("SetLife"),
                QStringLiteral("Poison"),       QStringLiteral("Draw"),
                QStringLiteral("ExchangeLife"), QStringLiteral("ExchangeLifeVariant")};
    }

    bool multipleTargets() const override
    {
        return true; // ExchangeLife takes two target players; plan() refuses the others when they have several
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ExchangeLife")) {
            return planExchange(link, ctx, out);
        }
        if (link.api == QLatin1String("ExchangeLifeVariant")) {
            return planExchangeVariant(link, ctx, out);
        }
        if (link.api == QLatin1String("SetLife") && link.has(QStringLiteral("Redistribute"))) {
            return planRedistribute(link, ctx, out);
        }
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
        if (ctx.targets.size() > 1 && link.api != QLatin1String("Draw")) {
            return QStringLiteral("%1 takes one target here, but this spell has %2 arrows; resolve it by hand")
                .arg(link.api)
                .arg(ctx.targets.size());
        }
        QList<Server_Player *> affected;
        if (link.api == QLatin1String("Draw") && !drawsAbstainers(link)) {
            // Every targeted player draws ("you and target opponent each draw" for TargetedAndYou).
            if (const QString why = definedresolver::affectedPlayers(link, ctx, affected); !why.isEmpty()) {
                return why;
            }
            if (ctx.targeted && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TargetedAndYou") &&
                ctx.caster && ctx.caster != ctx.targetPlayer) {
                affected.prepend(ctx.caster);
            }
        } else if (ctx.targeted) {
            if (!ctx.targetPlayer) {
                return QStringLiteral("%1 needs a player target, not a card").arg(link.api);
            }
            affected.append(ctx.targetPlayer);
        } else if (ctx.definedPlayers && !drawsAbstainers(link)) {
            QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
            if (defined == QLatin1String("ParentTarget") && rules::playerDefinedApis().contains(link.api)) {
                defined = QStringLiteral("Targeted"); // H10a: the lone targeting parent is the chain's target
            }
            affected = ctx.definedPlayers(defined);
        }
        if (link.api == QLatin1String("Draw") && drawsAbstainers(link)) {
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
        if (link.api == QLatin1String("Draw")) {
            return planDraw(link, ctx, out, affected);
        }
        if (affected.isEmpty()) {
            return {}; // nobody to act on
        }
        const QString api = link.api;
        if (api == QLatin1String("LosesGame") || api == QLatin1String("WinsGame")) {
            return planGameEnd(link, ctx, out, affected, api == QLatin1String("WinsGame"));
        }
        const bool setLife = api == QLatin1String("SetLife");
        int amount = 0;
        if (!effectsupport::amountOf(link, setLife ? QStringLiteral("LifeAmount") : QStringLiteral("Num"), ctx,
                                     &amount)) {
            return QStringLiteral("%1 has an amount the server can't work out; resolve it by hand").arg(api);
        }
        for (const Server_Player *p : affected) {
            if (setLife && !p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
            }
            if (!setLife && p->getPoisonCounterId() == -1) {
                return QStringLiteral("%1 has no poison counter").arg(p->getPlayerName());
            }
        }
        if (setLife) {
            const int target = qMax(0, amount);
            for (const Server_Player *p : affected) {
                if (const QString why = lifeChangeRefusal(ctx, p, target); !why.isEmpty()) {
                    return why; // nothing has changed yet
                }
            }
            out.effects.append(std::make_shared<SetLifeEffect>(affected, target, ctx.game,
                                                               ctx.caster ? ctx.caster->getPlayerId() : -1));
        } else {
            // Poison counters put on a player go through the player-counter replacements (CR 122.6); removal doesn't.
            QList<int> amounts;
            if (amount > 0 && ctx.library) {
                // A line about players can't be told from one about permanents when it can't be read.
                if (const Server_Card *replacer = effectsupport::blockingReplacer(
                        *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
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
        if (!step.addedBuffs.isEmpty()) {
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff == step.addedBuffs.value(0)) {
                    return {};
                }
            }
            return QStringLiteral("the P/T exchange has already lapsed or been undone");
        }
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
        if (!step.addedBuffs.isEmpty()) {
            game->removeEotBuffs(step.addedBuffs);
            return;
        }
        if (Server_Player *p = findLivePlayer(game, step.playerId)) {
            p->changeCounter(step.data.value(QStringLiteral("counterId")).toInt(),
                             -step.data.value(QStringLiteral("delta")).toInt(), ges);
        }
    }

private:
    static bool drawsAbstainers(const rules::ScriptAbility &link)
    {
        return link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("OppNonRememberedOwner");
    }

    /// "Redistribute any number of players' life totals": the caster picks the players, then who gets which total.
    static QString planRedistribute(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        auto refuse = [&](const QString &why) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        };
        if (ctx.targeted || link.has(QStringLiteral("Defined")) || !ctx.ask) {
            return refuse(QStringLiteral("SetLife Redistribute$ needs no targets; resolve it by hand"));
        }
        for (const Server_Player *p : ctx.players) {
            if (!p->hasLifeCounter()) {
                return refuse(QStringLiteral("%1 has no life counter").arg(p->getPlayerName()));
            }
        }
        const QString text = link.param(QStringLiteral("ChoicePrompt")).trimmed();
        PromptSpec pick;
        pick.kind = PromptSpec::PickPlayer;
        pick.min = 0;
        pick.max = ctx.players.size();
        pick.text = text.isEmpty() ? QStringLiteral("Choose any number of players") : text;
        for (const Server_Player *p : ctx.players) {
            pick.options.append({QStringLiteral("p%1").arg(p->getPlayerId()), p->getPlayerName(), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(pick, keys)) {
            return {};
        }
        QList<Server_Player *> chosen;
        for (Server_Player *p : ctx.players) {
            if (keys.contains(QStringLiteral("p%1").arg(p->getPlayerId()))) {
                chosen.append(p);
            }
        }
        if (chosen.size() < 2) {
            return {}; // one total dealt back to one player changes nothing
        }
        // Each chosen player, in turn, names whose total they take; the last one gets the one left.
        QList<Server_Player *> remaining = chosen;
        QList<int> totals;
        for (int i = 0; i < chosen.size(); ++i) {
            Server_Player *from = remaining.first();
            if (remaining.size() > 1) {
                PromptSpec give;
                give.kind = PromptSpec::PickPlayer;
                give.text = QStringLiteral("Whose life total does %1 take?").arg(chosen.at(i)->getPlayerName());
                for (const Server_Player *p : remaining) {
                    give.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                         QStringLiteral("%1 (%2)").arg(p->getPlayerName()).arg(p->getLifeTotal()),
                                         p->getPlayerId()});
                }
                QStringList answer;
                if (!ctx.ask(give, answer)) {
                    return {};
                }
                for (Server_Player *p : remaining) {
                    if (answer.value(0) == QStringLiteral("p%1").arg(p->getPlayerId())) {
                        from = p;
                    }
                }
            }
            remaining.removeAll(from);
            totals.append(from->getLifeTotal());
        }
        for (int i = 0; i < chosen.size(); ++i) {
            if (const QString why = lifeChangeRefusal(ctx, chosen.at(i), totals.at(i)); !why.isEmpty()) {
                return refuse(why);
            }
        }
        out.effects.append(std::make_shared<RedistributeLifeEffect>(chosen, totals, ctx.game,
                                                                    ctx.caster ? ctx.caster->getPlayerId() : -1));
        return {};
    }

    /// You and one target player, or two target players (TargetMin$ 2, TargetMax$ 2).
    static QString planExchange(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.targeted) {
            return QStringLiteral("ExchangeLife has no target player; resolve it by hand");
        }
        const bool pair = link.param(QStringLiteral("TargetMax")).trimmed() == QLatin1String("2");
        if (ctx.targets.size() != (pair ? 2 : 1)) {
            return QStringLiteral("ExchangeLife needs %1 target player(s), not %2; resolve it by hand")
                .arg(pair ? 2 : 1)
                .arg(ctx.targets.size());
        }
        QList<Server_Player *> players;
        if (!pair) {
            players.append(ctx.caster);
        }
        for (const EffectTarget &t : ctx.targets) {
            if (!t.player || t.card) {
                return QStringLiteral("ExchangeLife needs a player target, not a card");
            }
            players.append(t.player);
        }
        if (players.size() != 2 || !players[0] || !players[1]) {
            return QStringLiteral("ExchangeLife can't name both players; resolve it by hand");
        }
        for (const Server_Player *p : players) {
            if (!p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
            }
        }
        // Both halves are tested before anything changes: one replaceable half leaves the whole exchange to the
        // players.
        const int a = players[0]->getLifeTotal();
        const int b = players[1]->getLifeTotal();
        if (a != b && players[0] != players[1]) {
            if (const QString why = lifeChangeRefusal(ctx, players[0], b); !why.isEmpty()) {
                return why;
            }
            if (const QString why = lifeChangeRefusal(ctx, players[1], a); !why.isEmpty()) {
                return why;
            }
        }
        // REMEMBER-LIFE: the numbers the following links read as `Count$RememberedNumber`. The exchange is planned
        // from the totals it reads now, so both are known before it runs; a locked half leaves the resolve by hand.
        if (ctx.remembered) {
            if (link.param(QStringLiteral("RememberDifference")).trimmed() == QLatin1String("True")) {
                ctx.remembered->amount = qAbs(a - b);
                ctx.remembered->produced = true;
            } else if (link.param(QStringLiteral("RememberOwnLoss")).trimmed() == QLatin1String("True")) {
                // How much the caster loses: its life before the exchange minus the total it takes over. A caster
                // in neither half loses nothing (Forge remembers 0), rather than the first player's loss.
                int ownLoss = 0;
                if (players[0] == ctx.caster) {
                    ownLoss = a - b;
                } else if (players[1] == ctx.caster) {
                    ownLoss = b - a;
                }
                ctx.remembered->amount = qMax(0, ownLoss);
                ctx.remembered->produced = true;
            }
        }
        out.effects.append(std::make_shared<ExchangeLifeEffect>(players[0], players[1], ctx.game,
                                                                ctx.caster ? ctx.caster->getPlayerId() : -1));
        return {};
    }

    /// ExchangeLifeVariant: one player and the source permanent exchange the player's life total with the
    /// permanent's power (Mode$ Power) or toughness (Mode$ Toughness).
    static QString planExchangeVariant(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        auto refuse = [&](const QString &why) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        };
        const QString mode = link.param(QStringLiteral("Mode")).trimmed();
        const bool power = mode == QLatin1String("Power");
        if (!power && mode != QLatin1String("Toughness")) {
            return refuse(
                QStringLiteral("%1 is not a stat the server exchanges with life; resolve it by hand").arg(mode));
        }
        Server_Player *player = nullptr;
        if (ctx.targeted) {
            if (ctx.targets.size() != 1 || !ctx.targetPlayer) {
                return refuse(QStringLiteral("ExchangeLifeVariant needs one player target; resolve it by hand"));
            }
            player = ctx.targetPlayer;
        } else {
            if (!ctx.definedPlayers) {
                return refuse(QStringLiteral("the player is not known; resolve it by hand"));
            }
            const QList<Server_Player *> defined = ctx.definedPlayers(QStringLiteral("You"));
            if (defined.size() != 1 || !defined.first()) {
                return refuse(QStringLiteral("ExchangeLifeVariant needs exactly one player; resolve it by hand"));
            }
            player = defined.first();
        }
        Server_Card *source = ctx.sourcePermanent;
        if (!source || !source->getZone() || source->getZone()->getName() != ZoneNames::TABLE) {
            return refuse(QStringLiteral("the source left the battlefield; nothing is exchanged"));
        }
        if (!ctx.library) {
            return refuse(QStringLiteral("the %1 of %2 is not known; resolve it by hand")
                              .arg(power ? QStringLiteral("power") : QStringLiteral("toughness"), nameOf(source)));
        }
        Server_Player *controller = qobject_cast<Server_Player *>(source->getZone()->getPlayer());
        rules::CardFacts facts = serverrules::factsOf(*ctx.library, source, controller && controller == ctx.caster);
        int basePower = 0;
        int baseToughness = 0;
        if (!facts.powerKnown && source->getPT().isEmpty() &&
            serverrules::basePtOf(*ctx.library, source, basePower, baseToughness)) {
            facts.powerKnown = true; // no displayed P/T yet: the script's
            facts.power = basePower;
            facts.toughness = baseToughness;
        }
        if (!facts.powerKnown) {
            return refuse(QStringLiteral("the %1 of %2 is not known; resolve it by hand")
                              .arg(power ? QStringLiteral("power") : QStringLiteral("toughness"), nameOf(source)));
        }
        const int stat = power ? facts.power : facts.toughness;
        if (!player->hasLifeCounter()) {
            return refuse(QStringLiteral("%1 has no life counter").arg(player->getPlayerName()));
        }
        if (const QString why = lifeChangeRefusal(ctx, player, stat); !why.isEmpty()) {
            return refuse(why);
        }
        if (stat == player->getLifeTotal()) {
            out.counts = false; // the exchange would change nothing
            return {};
        }
        const QString sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<ExchangeLifeVariantEffect>(ctx.game, player, source, ctx.library, power,
                                                                       stat, sourceName, ctx.caster));
        return {};
    }

    /// C1-10: at least one drawer's draw is replaced by a body. Every drawer is planned in order: a plain one draws
    /// as before, a replaced one runs the body's effects (each drawer's cards, then its life loss). RememberDrawn
    /// remembers the cards that are really drawn, and a replaced draw remembers nothing; a plain draw from a library a
    /// body may have changed (the replaced player's, the body controller's, or any when the body names other players)
    /// is refused when the cards are remembered, because the top of that library is no longer known.
    static QString planReplacedDraws(const rules::ScriptAbility &link,
                                     const EffectPlanContext &ctx,
                                     EffectPlan &out,
                                     const QList<Server_Player *> &drawers,
                                     const QList<effectsupport::DrawReplacementPlan> &drawPlans)
    {
        const bool remember = ctx.remembered && link.has(QStringLiteral("RememberDrawn"));
        const bool reveal = link.has(QStringLiteral("Reveal")); // DRAW-REVEAL
        QHash<const Server_Player *, int> taken;                // cards each library has given up, as planned
        QSet<const Server_Player *> ownTouched;
        // Libraries a planned body may have changed, including by an earlier link.
        QSet<const Server_Player *> &touched = ctx.libraryTouched ? *ctx.libraryTouched : ownTouched;
        const auto cantFollow = [&]() {
            const QString reason = QStringLiteral("a draw replacement changes this draw in a way the server "
                                                  "can't follow here; draw by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            out.effects.clear();
            return reason;
        };
        const auto rememberDrawn = [&](const Server_Player *who, int count) {
            const Server_CardZone *deck = who->getZones().value(ZoneNames::DECK);
            const int earlier = ctx.libraryTaken ? ctx.libraryTaken->value(who) : 0;
            const int start = earlier + taken.value(who);
            const int size = deck ? int(deck->getCards().size()) : 0;
            for (int i = start; i < qMin(size, start + count); ++i) {
                ctx.remembered->cards.append(deck->getCards().at(i));
            }
            taken[who] += qMax(0, qMin(count, size - start));
        };
        for (int idx = 0; idx < drawers.size(); ++idx) {
            Server_Player *p = drawers.at(idx);
            const effectsupport::DrawReplacementPlan &drawPlan = drawPlans.at(idx);
            if (drawPlan.outcomes.isEmpty()) {
                if (remember && drawPlan.draws > 0 && touched.contains(p)) {
                    return cantFollow();
                }
                if (remember) {
                    rememberDrawn(p, drawPlan.draws);
                } else if (ctx.libraryPlan) {
                    ctx.libraryPlan->noteDrawn(p, drawPlan.draws);
                }
                out.effects.append(std::make_shared<RememberedDrawEffect>(
                    QList<Server_Player *>{p}, QList<int>{drawPlan.draws}, QList<int>{drawPlan.loseLife}, reveal));
                continue;
            }
            // Questions the body asks are answered in plan order: stop at the first one still open.
            bool pending = false;
            EffectPlanContext drawCtx = ctx;
            drawCtx.libraryChangedBefore = ctx.libraryChangedBefore || idx > 0;
            drawCtx.libraryTouchedLater = ctx.libraryTouchedLater || idx + 1 < drawers.size();
            if (ctx.ask) {
                const auto askOuter = ctx.ask;
                drawCtx.ask = [&pending, askOuter](const PromptSpec &spec, QStringList &keys) {
                    const bool answered = askOuter(spec, keys);
                    pending = pending || !answered;
                    return answered;
                };
            }
            for (const effectsupport::DrawOutcome &outcome : drawPlan.outcomes) {
                const Server_Player *drawnFor = outcome.drawer ? outcome.drawer : p;
                if (outcome.body) {
                    touched.insert(p);
                    touched.insert(outcome.bodyController);
                    if (ctx.libraryBodyRan) {
                        ctx.libraryBodyRan->insert(p);
                    }
                    const rules::CardFace *bodyFace =
                        ctx.library ? serverrules::faceOf(*ctx.library, outcome.body) : nullptr;
                    static const QRegularExpression otherPlayers(QStringLiteral("\\b(Opponent|Player)\\b"));
                    for (const QString &svar : bodyFace ? bodyFace->svars.values() : QList<QString>()) {
                        if (!svar.contains(otherPlayers)) {
                            continue;
                        }
                        for (auto *participant : ctx.game->getPlayers()) {
                            if (const auto *any = qobject_cast<const Server_Player *>(participant)) {
                                touched.insert(any);
                            }
                        }
                    }
                } else if (remember && outcome.draws > 0) {
                    if (touched.contains(drawnFor)) {
                        return cantFollow();
                    }
                    rememberDrawn(drawnFor, outcome.draws);
                }
            }
            if (const QString reason = effecthandlers::planDrawOutcomes(
                    drawCtx, p, drawPlan,
                    [reveal, remember, &ctx](Server_Player *who, int count) -> std::shared_ptr<PlannedEffect> {
                        if (!remember && ctx.libraryPlan) {
                            ctx.libraryPlan->noteDrawn(who, count);
                        }
                        return std::make_shared<RememberedDrawEffect>(QList<Server_Player *>{who}, QList<int>{count},
                                                                      QList<int>{0}, reveal);
                    },
                    out.effects);
                !reason.isEmpty()) {
                out.effects.clear();
                return reason;
            }
            if (pending) {
                return {}; // the resolver reports the question and plans again with the answer
            }
            if (drawPlan.loseLife > 0) {
                out.effects.append(std::make_shared<RememberedDrawEffect>(QList<Server_Player *>{p}, QList<int>{0},
                                                                          QList<int>{drawPlan.loseLife}, reveal));
            }
        }
        if (remember) {
            ctx.remembered->produced = true;
        }
        return {};
    }

    static QString planDraw(const rules::ScriptAbility &link,
                            const EffectPlanContext &ctx,
                            EffectPlan &out,
                            const QList<Server_Player *> &drawers)
    {
        int amount = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("NumCards"), ctx, &amount, QStringLiteral("1"))) {
            return QStringLiteral("this spell has no draw amount the server can work out; resolve it by hand");
        }
        amount = qMax(0, amount);                               // "A minus B" below zero draws nothing
        const bool reveal = link.has(QStringLiteral("Reveal")); // DRAW-REVEAL
        QList<int> drawCounts;
        QList<int> lifeLosses;
        QList<effectsupport::DrawReplacementPlan> drawPlans;
        bool anyBody = false;
        // S4c2: OptionalDecider$ True / Opponent: each drawer answers its own "may draw", one answer per player.
        QList<Server_Player *> willDraw;
        const QString decider = link.param(QStringLiteral("OptionalDecider")).trimmed();
        for (Server_Player *p : drawers) {
            if (!decider.isEmpty()) {
                if ((decider == QLatin1String("Opponent") && p == ctx.caster) || !ctx.ask) {
                    const QString why =
                        QStringLiteral("this draw is up to a player the server can't ask; draw by hand");
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                                      QStringLiteral("resolve"));
                    return why;
                }
                PromptSpec may;
                may.kind = PromptSpec::Confirm;
                may.responderId = p->getPlayerId();
                may.text = QStringLiteral("Do you want to draw a card for %1?").arg(nameOf(ctx.spell));
                may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                               {QStringLiteral("no"), QStringLiteral("No")}};
                QStringList mayKeys;
                if (!ctx.ask(may, mayKeys)) {
                    return {}; // the resolver reports the question and plans again with the answer
                }
                if (mayKeys.value(0) != QLatin1String("yes")) {
                    continue;
                }
            }
            willDraw.append(p);
        }
        if (!decider.isEmpty()) {
            if (ctx.remembered && link.has(QStringLiteral("RememberDrawn"))) {
                ctx.remembered->produced = true; // "nobody drew" still remembers an empty set
            }
            if (willDraw.isEmpty()) {
                return {};
            }
        }
        QList<Server_Player *> drawersNow = decider.isEmpty() ? drawers : willDraw;
        // DRAW-UPTO: `Upto$ True` lets each drawer pick 0..NumCards; one who picks 0 draws nothing (no step, nothing
        // remembered), the others draw what they picked. A question still open stops the plan until it is answered.
        QHash<const Server_Player *, int> pickedAmount;
        if (link.param(QStringLiteral("Upto")).trimmed() == QLatin1String("True")) {
            QList<Server_Player *> drawing;
            for (Server_Player *p : drawersNow) {
                if (!ctx.ask) {
                    const QString why =
                        QStringLiteral("this draw is up to a player the server can't ask; draw by hand");
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                                      QStringLiteral("resolve"));
                    return why;
                }
                PromptSpec howMany;
                howMany.kind = PromptSpec::PickMode;
                howMany.min = 1;
                howMany.max = 1;
                howMany.responderId = p->getPlayerId();
                howMany.text = QStringLiteral("Draw up to %1 cards for %2").arg(amount).arg(nameOf(ctx.spell));
                for (int n = 0; n <= amount; ++n) {
                    howMany.options.append({QString::number(n), QString::number(n)});
                }
                QStringList howKeys;
                if (!ctx.ask(howMany, howKeys)) {
                    return {}; // the resolver reports the question and plans again with the answer
                }
                bool howOk = false;
                const int picked = howKeys.value(0).toInt(&howOk);
                if (!howOk || picked < 0 || picked > amount) {
                    const QString why = QStringLiteral("the number chosen is not on offer; draw by hand");
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                                      QStringLiteral("resolve"));
                    return why;
                }
                if (picked > 0) {
                    pickedAmount.insert(p, picked);
                    drawing.append(p);
                }
            }
            drawersNow = drawing;
            if (drawersNow.isEmpty()) {
                if (ctx.remembered && link.has(QStringLiteral("RememberDrawn"))) {
                    ctx.remembered->produced = true; // "nobody drew" still remembers an empty set
                }
                return {};
            }
        }
        for (Server_Player *p : drawersNow) {
            // Earlier links' cards are still in the library here, but count as drawn for this one.
            effectsupport::DrawCheckContext check =
                ctx.libraryPlan ? ctx.libraryPlan->checkFor(p) : effectsupport::DrawCheckContext();
            check.isCycling = ctx.spell && ctx.spell->isOfferedTrigger() &&
                              ctx.spell->getOfferedTrigger() == rules::kImmediateTriggerOffer &&
                              ctx.spell->getOfferedTriggerSvar().trimmed() == effecthandlers::kCyclingDrawSvar;
            const effectsupport::DrawReplacementPlan drawPlan = effectsupport::planDrawReplacement(
                ctx.game, *ctx.library, p, pickedAmount.value(p, amount), check, effectsupport::DrawBodies::Allow);
            if (drawPlan.refusedBy) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, drawPlan.gapApi,
                                  drawPlan.refusalReason, QStringLiteral("resolve"));
                return drawPlan.refusalReason;
            }
            anyBody = anyBody || !drawPlan.outcomes.isEmpty();
            drawPlans.append(drawPlan);
            drawCounts.append(drawPlan.draws);
            lifeLosses.append(drawPlan.loseLife);
        }
        if (anyBody) {
            return planReplacedDraws(link, ctx, out, drawersNow, drawPlans);
        }
        if (ctx.remembered && link.has(QStringLiteral("RememberDrawn"))) {
            bool topUnknown = false;
            for (int idx = 0; idx < drawersNow.size() && ctx.libraryTouched; ++idx) {
                topUnknown = topUnknown || (drawCounts.at(idx) > 0 && ctx.libraryTouched->contains(drawersNow.at(idx)));
            }
            if (topUnknown) {
                const QString why = QStringLiteral("a draw replacement changed a library earlier in this effect; "
                                                   "draw by hand");
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                                  QStringLiteral("resolve"));
                return why;
            }
            ctx.remembered->produced = true;
            for (int idx = 0; idx < drawersNow.size(); ++idx) {
                const Server_Player *p = drawersNow.at(idx);
                const Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
                // Earlier links of this plan take their cards off the top first.
                const int earlier = ctx.libraryTaken ? ctx.libraryTaken->value(p) : 0;
                const int size = deck ? int(deck->getCards().size()) : 0;
                for (int i = earlier; i < qMin(size, earlier + drawCounts.at(idx)); ++i) {
                    ctx.remembered->cards.append(deck->getCards().at(i));
                }
            }
        }
        if (!(ctx.remembered && link.has(QStringLiteral("RememberDrawn")))) {
            // A plain draw is the resolver's own step, so a late amount or guard applies to it.
            for (int idx = 0; idx < drawersNow.size(); ++idx) {
                Server_Player *p = drawersNow.at(idx);
                if (ctx.libraryPlan) {
                    ctx.libraryPlan->noteDrawn(p, drawCounts.at(idx));
                }
                resolvearms::Step drawStep{resolvearms::Step::Draw, {p}, drawCounts.at(idx)};
                drawStep.reveal = reveal;
                out.steps.append(drawStep);
                if (lifeLosses.at(idx) > 0) {
                    resolvearms::Step lossStep{resolvearms::Step::Life, {p}, -lifeLosses.at(idx)};
                    lossStep.noLossCause = true;
                    out.steps.append(lossStep);
                }
            }
            return {};
        }
        out.effects.append(
            std::make_shared<RememberedDrawEffect>(drawersNow, std::move(drawCounts), std::move(lifeLosses), reveal));
        return {};
    }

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
            winners.removeIf([&](Server_Player *p) { return gameEndShielded(ctx, p, {}, true); });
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
        } else {
            losers = winners;
        }
        // S5c: a `GameLoss | Layer$ CantHappen` line keeps its player in the game: no notice and no concede offer for
        // them. An effect that says "lose the game" names no reason, so only a shield for every reason applies.
        losers.removeIf([&](Server_Player *p) { return gameEndShielded(ctx, p, {}, false); });
        // t8-832: a player an Effect holds a GameLoss body for ("the next time you would lose the game this turn,
        // instead draw three cards and your life total becomes 5") does not lose: the body runs and the Effect is
        // used up. No notice and no concede offer for them.
        if (!wins && ctx.game && ctx.library) {
            QSet<int> usedEffects;
            QList<Server_Player *> keptLosers;
            for (Server_Player *p : losers) {
                bool replaced = false;
                for (const serverrules::EffectReplacementSource &held :
                     serverrules::effectReplacementSources(ctx.game, *ctx.library)) {
                    if (replaced || held.controller != p || usedEffects.contains(held.effectId)) {
                        continue;
                    }
                    for (qsizetype i = 0; i < held.lines.size() && !replaced; ++i) {
                        const rules::ScriptAbility &line = held.lines.at(i);
                        if (line.api != QLatin1String("GameLoss")) {
                            continue;
                        }
                        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*held.face, line);
                        if (!(spec.events & rules::ReplacementSpec::GameLossEvent) || !spec.runChain ||
                            !held.retiresEffect.value(i) || !spec.bodySupported(*held.face)) {
                            continue;
                        }
                        effecthandlers::ReplacementBodyRequest request{
                            ctx, const_cast<Server_Card *>(held.card), held.controller, p, *held.face, spec};
                        request.enforceAllowList = false; // bodySupported was checked just above
                        request.retireEffectId = held.effectId;
                        request.effectRetiredByCaller = true;
                        request.heldEffectId = held.effectId;
                        request.hasRemembered = true;
                        request.rememberedPlayers = held.rememberedPlayers;
                        for (const Server_Card *card : held.remembered) {
                            request.rememberedCards.append(const_cast<Server_Card *>(card));
                        }
                        request.seededChosenNumber = held.chosenNumber;
                        QList<std::shared_ptr<PlannedEffect>> body;
                        if (const QString why = effecthandlers::planReplacementBody(request, body); !why.isEmpty()) {
                            return why; // the gap is recorded by the planner
                        }
                        out.effects.append(body);
                        out.effects.append(std::make_shared<RetireGameLossEffect>(ctx.game, held.effectId));
                        usedEffects.insert(held.effectId);
                        replaced = true;
                    }
                }
                if (!replaced) {
                    keptLosers.append(p);
                }
            }
            losers = keptLosers;
            if (!wins && losers.isEmpty()) {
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

std::shared_ptr<const EffectHandler> effecthandlers::makeLifeEndHandler()
{
    return std::make_shared<LifeEndHandler>();
}
