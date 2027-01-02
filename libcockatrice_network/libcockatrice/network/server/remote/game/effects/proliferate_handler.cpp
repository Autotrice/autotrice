// Proliferate: the resolve side. The support side is libcockatrice/rules/effects/proliferate.cpp.
//
// The caster answers one PICK_CARDS prompt (min 0) listing every permanent that has a counter and every player
// who has a counter that proliferates (poison, energy, experience, rad and similar; never life or commander
// damage). Each picked permanent gets one more of each kind of counter it has, each picked player one more of each
// such counter. Amount$ N asks that question N times (a separate choice each time, CR 701.34); the options are the same
// each time, because proliferating adds no new kind of counter. Nothing is cached: the kinds are read from the live
// board when the effect runs. Counter replacement effects apply: each counter added to a permanent goes through
// effectsupport::replacedCounterCount and each added to a player through replacedPlayerCounterCount (the proliferating
// player puts them), counted on the board as each round finds it. A replacement line the server can't read that could
// apply refuses the resolve before the question. `RememberPut$ True` remembers the picked permanents that really get a
// counter, for the later links of the resolve (`Valid Permanent.IsRemembered`). The undo step lists every counter
// actually raised with the value it reached, and refuses when one has changed since.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/proliferate_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>
#include <tuple>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Proliferate");

/// Most options one prompt lists; a board with more counters than this is left for the players.
constexpr int kMaxOptions = 150;
/// Most repeats one resolve asks about.
constexpr int kMaxRounds = 20;

bool proliferates(const Server_Player *p, const Server_Counter *counter)
{
    if (!counter || counter->getCount() <= 0) {
        return false;
    }
    if (counter->getId() == p->getPoisonCounterId()) {
        return true;
    }
    return !rules::playerCounterName(counter->getName()).isEmpty();
}

bool cardHasCounters(const Server_Card *card)
{
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        if (it.value() > 0) {
            return true;
        }
    }
    return false;
}

bool playerHasCounters(const Server_Player *p)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (proliferates(p, counter)) {
            return true;
        }
    }
    return false;
}

/// How many more counters of the kind @p counterId the @p caster's proliferate puts on @p card, as the board stands.
int addedCounters(const rules::CardScriptLibrary *library,
                  const QList<Server_Player *> &players,
                  Server_Card *card,
                  Server_Player *controller,
                  int counterId,
                  Server_Player *caster)
{
    if (!library) {
        return 1;
    }
    return effectsupport::replacedCounterCount(*library, players, card, controller,
                                               effectsupport::counterKindOf(card, counterId), 1, caster);
}

class ProliferateEffect : public PlannedEffect
{
public:
    struct CardPick
    {
        Server_Player *controller;
        int cardId;
    };

    struct Round
    {
        QList<CardPick> cards;
        QList<Server_Player *> players;
    };

    ProliferateEffect(QList<Round> _rounds,
                      Server_Player *_caster,
                      const rules::CardScriptLibrary *_library,
                      QList<Server_Player *> _players,
                      int _times)
        : rounds(std::move(_rounds)), caster(_caster), library(_library), players(std::move(_players)), times(_times)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // Mode$ Proliferate triggers fire once per proliferate action, whatever it changes (CR 701.34).
        if (caster) {
            for (int i = 0; i < times; ++i) {
                caster->getGame()->notePlayerEvent(rules::TriggerSpec::Event::Proliferate, caster->getPlayerId());
            }
        }
        // One undo step for all rounds: undo checks every step against the final board, so each counter is listed
        // once, with its total change.
        QMap<std::tuple<int, int, int>, std::pair<int, int>> cardTotals; // (player, card, counter) -> (delta, after)
        QMap<std::pair<int, int>, std::pair<int, int>> playerTotals;     // (player, counter) -> (delta, after)
        for (const Round &round : rounds) {
            for (const CardPick &pick : round.cards) {
                Server_Card *card =
                    serverrules::tableCard(pick.controller->getGame(), pick.controller->getPlayerId(), pick.cardId);
                if (!card) {
                    continue; // it left or phased out since the question was asked: skip, never refuse
                }
                Server_CardZone *table = card->getZone();
                const QMap<int, int> counters = card->getCounters();
                for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
                    if (it.value() <= 0) {
                        continue;
                    }
                    const int before = card->getCounter(it.key());
                    const QString kind = effectsupport::counterKindOf(card, it.key());
                    // A name put by kind lands on the first counter of that name; a second counter with the same name
                    // (set by hand under its own id) is put by its id like an unnamed one.
                    if (!kind.isEmpty() && card->counterIdForType(kind) == it.key()) {
                        // addCounters applies the counter replacements (CR 614.1) to the one counter.
                        (void)effecthandlers::addCounters(ges, pick.controller, table, card, kind, 1,
                                                          {caster, cause.ability}, nullptr, false);
                    } else {
                        // A counter with no name, or a second one of a name, is put by its id.
                        (void)effecthandlers::addCountersById(ges, pick.controller, card, it.key(), 1,
                                                              {caster, cause.ability});
                    }
                    const int after = card->getCounter(it.key());
                    if (after != before) {
                        auto &total = cardTotals[{pick.controller->getPlayerId(), card->getId(), it.key()}];
                        total = {total.first + after - before, after};
                    }
                }
            }
            for (Server_Player *p : round.players) {
                const QList<Server_Counter *> all = p->getCounters().values();
                for (const Server_Counter *counter : all) {
                    if (!proliferates(p, counter)) {
                        continue;
                    }
                    const int id = counter->getId();
                    const int before = counter->getCount();
                    const int added =
                        library ? effectsupport::replacedPlayerCounterCount(
                                      *library, players, p, rules::playerCounterName(counter->getName()), 1, caster)
                                : 1;
                    if (added <= 0) {
                        continue;
                    }
                    p->changeCounter(id, added, ges);
                    const Server_Counter *now = p->getCounters().value(id, nullptr);
                    if (now && now->getCount() != before) {
                        auto &total = playerTotals[{p->getPlayerId(), id}];
                        total = {total.first + now->getCount() - before, now->getCount()};
                        if (Server_Game *game = p->getGame()) {
                            const int placer = game->setCounterActor(caster->getPlayerId());
                            game->notePlayerCounterEvent(p->getPlayerId(), rules::playerCounterKey(counter->getName()),
                                                         now->getCount() - before);
                            game->setCounterActor(placer);
                        }
                    }
                }
            }
        }
        if (cardTotals.isEmpty() && playerTotals.isEmpty()) {
            return;
        }
        QVariantList cardChanges; // flattened (player id, card id, counter id, delta, value after)
        for (auto it = cardTotals.cbegin(); it != cardTotals.cend(); ++it) {
            const auto &[playerId, cardId, counterId] = it.key();
            cardChanges << playerId << cardId << counterId << it.value().first << it.value().second;
        }
        QVariantList playerChanges; // flattened (player id, counter id, delta, value after)
        for (auto it = playerTotals.cbegin(); it != playerTotals.cend(); ++it) {
            playerChanges << it.key().first << it.key().second << it.value().first << it.value().second;
        }
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), -1);
        step.data.insert(QStringLiteral("cards"), cardChanges);
        step.data.insert(QStringLiteral("players"), playerChanges);
        undoSteps.append(step);
    }

private:
    QList<Round> rounds;
    Server_Player *caster;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
    int times; ///< how many proliferate actions this effect stands for (Amount$)
};

class ProliferateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Proliferate")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const CauseScope causeScope(ctx, out);
        if (ctx.targeted) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        const std::shared_ptr<const rules::ProliferateSpec> proliferateSpec =
            rules::ProliferateSpec::cached(link, ctx.svars);
        int times = 1;
        if (proliferateSpec->hasAmount) {
            if (proliferateSpec->fixedAmount) {
                times = *proliferateSpec->fixedAmount;
            } else if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &times)) {
                return QStringLiteral("how many times to proliferate can't be worked out; proliferate by hand");
            }
        }
        // Proliferating nothing still leaves an (empty) remembered set for the later links.
        const bool remembers =
            proliferateSpec->rememberPut != rules::ScriptAbility::FlagState::Absent && ctx.remembered;
        if (times <= 0) {
            if (remembers) {
                ctx.remembered->produced = true;
            }
            return {};
        }
        if (ctx.library) {
            // "If you would proliferate, proliferate twice instead" (Tekuthal): each proliferate runs again.
            const Server_Card *unknown = nullptr;
            const int repeat = effectsupport::replacedEventTimes(*ctx.library, ctx.players, ctx.caster,
                                                                 rules::ReplacementSpec::ProliferateEvent, &unknown);
            if (unknown) {
                const QString reason =
                    QStringLiteral("%1 changes how you proliferate; proliferate by hand").arg(nameOf(unknown));
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            times *= repeat;
        }
        if (times > kMaxRounds) {
            return QStringLiteral("too many times to ask about; proliferate by hand");
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.min = 0;
        prompt.text = QStringLiteral("Proliferate: choose any number of permanents and players with counters");
        for (Server_Player *p : ctx.players) {
            for (const Server_Card *card : serverrules::permanentsOf(p)) {
                if (!cardHasCounters(card)) {
                    continue;
                }
                const QMap<int, int> counters = ctx.library ? card->getCounters() : QMap<int, int>();
                for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
                    const Server_Card *replacer =
                        it.value() > 0 ? effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                                       effectsupport::CounterPlacement::moreOf(
                                                                           card, p, it.key(), ctx.caster, ctx.spell))
                                       : nullptr;
                    if (replacer) {
                        return QStringLiteral("%1 changes how counters are put on %2; proliferate by hand")
                            .arg(nameOf(replacer), nameOf(card));
                    }
                }
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(card->getId());
                o.label = nameOf(card);
                o.playerId = p->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
        }
        for (Server_Player *p : ctx.players) {
            if (playerHasCounters(p)) {
                const QList<Server_Counter *> counters =
                    ctx.library ? p->getCounters().values() : QList<Server_Counter *>();
                for (const Server_Counter *counter : counters) {
                    const Server_Card *replacer =
                        proliferates(p, counter)
                            ? effectsupport::counterBlocker(
                                  *ctx.library, ctx.players,
                                  effectsupport::CounterPlacement::onPlayer(
                                      p, rules::playerCounterName(counter->getName()), ctx.caster, ctx.spell))
                            : nullptr;
                    if (replacer) {
                        return QStringLiteral("%1 changes how counters are put on players; proliferate by hand")
                            .arg(nameOf(replacer));
                    }
                }
                PromptOption o;
                o.key = QStringLiteral("p%1").arg(p->getPlayerId());
                o.label = p->getPlayerName();
                o.playerId = p->getPlayerId();
                prompt.options.append(o);
            }
        }
        if (prompt.options.isEmpty()) {
            if (remembers) {
                ctx.remembered->produced = true;
            }
            // Nothing has a counter: still a proliferate action per time (CR 701.34), so its triggers fire.
            out.effects.append(std::make_shared<ProliferateEffect>(QList<ProliferateEffect::Round>(), ctx.caster,
                                                                   ctx.library, ctx.players, times));
            return {};
        }
        if (prompt.options.size() > kMaxOptions) {
            return QStringLiteral("too many permanents have counters to list; proliferate by hand");
        }
        prompt.max = prompt.options.size();
        const QString text = prompt.text;
        QList<ProliferateEffect::Round> rounds;
        for (int i = 0; i < times; ++i) {
            if (times > 1) {
                prompt.text = QStringLiteral("%1 (%2 of %3)").arg(text).arg(i + 1).arg(times);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            ProliferateEffect::Round round;
            for (const QString &key : keys) {
                if (key.startsWith(QLatin1Char('p'))) {
                    Server_Player *p = findLivePlayer(ctx.game, key.mid(1).toInt());
                    if (!p) {
                        return QStringLiteral("a chosen player is no longer in the game");
                    }
                    round.players.append(p);
                } else {
                    const QStringList parts = key.mid(1).split(QLatin1Char(':'));
                    Server_Player *p = parts.size() == 2 ? findLivePlayer(ctx.game, parts[0].toInt()) : nullptr;
                    if (!p) {
                        return QStringLiteral("a chosen permanent is no longer on the battlefield");
                    }
                    round.cards.append({p, parts[1].toInt()});
                }
            }
            if (!round.cards.isEmpty() || !round.players.isEmpty()) {
                rounds.append(round);
            }
        }
        if (remembers) {
            ctx.remembered->produced = true;
            for (const ProliferateEffect::Round &round : rounds) {
                for (const ProliferateEffect::CardPick &pick : round.cards) {
                    Server_Card *card = serverrules::tableCard(ctx.game, pick.controller->getPlayerId(), pick.cardId);
                    if (card && !ctx.remembered->cards.contains(card) && getsCounter(card, pick.controller, ctx)) {
                        ctx.remembered->cards.append(card);
                    }
                }
            }
        }
        if (times > 0) {
            // Even with no picks: proliferating is an action (CR 701.34), so its triggers still fire.
            out.effects.append(
                std::make_shared<ProliferateEffect>(rounds, ctx.caster, ctx.library, ctx.players, times));
        }
        return {};
    }

    /// Whether proliferating @p card puts at least one counter on it (a replacement effect may stop them all).
    static bool getsCounter(Server_Card *card, Server_Player *controller, const EffectPlanContext &ctx)
    {
        const QMap<int, int> counters = card->getCounters();
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            if (it.value() > 0 && addedCounters(ctx.library, ctx.players, card, controller, it.key(), ctx.caster) > 0) {
                return true;
            }
        }
        return false;
    }

    static Server_Card *findPhysicalCard(Server_Player *player, int cardId)
    {
        // Undo restores the physical card even if it phased out.
        for (Server_Card *card : serverrules::tableCardsOf(player)) {
            if (card->getId() == cardId) {
                return card;
            }
        }
        return nullptr;
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        for (int i = 0; i + 4 < cards.size(); i += 5) {
            Server_Player *p = findLivePlayer(game, cards[i].toInt());
            const Server_Card *card = findPhysicalCard(p, cards[i + 1].toInt());
            if (!card) {
                return QStringLiteral("a permanent that was given a counter is no longer on the battlefield");
            }
            if (card->getCounter(cards[i + 2].toInt()) != cards[i + 4].toInt()) {
                return QStringLiteral("the counters on %1 have changed since the resolve").arg(nameOf(card));
            }
        }
        const QVariantList players = step.data.value(QStringLiteral("players")).toList();
        for (int i = 0; i + 3 < players.size(); i += 4) {
            Server_Player *p = findLivePlayer(game, players[i].toInt());
            const Server_Counter *counter = p ? p->getCounters().value(players[i + 1].toInt(), nullptr) : nullptr;
            if (!counter || counter->getCount() != players[i + 3].toInt()) {
                return QStringLiteral("a player's counters have changed since the resolve");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        for (int i = 0; i + 4 < cards.size(); i += 5) {
            Server_Player *p = findLivePlayer(game, cards[i].toInt());
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(cards[i + 1].toInt());
            cmd.set_counter_id(cards[i + 2].toInt());
            cmd.set_counter_value(cards[i + 4].toInt() - cards[i + 3].toInt());
            ResponseContainer rc(0);
            p->cmdSetCardCounter(cmd, rc, ges);
        }
        const QVariantList players = step.data.value(QStringLiteral("players")).toList();
        for (int i = 0; i + 3 < players.size(); i += 4) {
            Server_Player *p = findLivePlayer(game, players[i].toInt());
            p->changeCounter(players[i + 1].toInt(), -players[i + 2].toInt(), ges);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeProliferateHandler()
{
    return std::make_shared<ProliferateHandler>();
}
