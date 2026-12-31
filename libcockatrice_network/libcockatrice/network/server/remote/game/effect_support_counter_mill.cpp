// Counter, mill and event-count replacements, split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using serverrules::faceOf;

namespace effectsupport
{
CounterWish counterWish(const QString &normalizedType)
{
    static const QSet<QString> helps = {QStringLiteral("+1/+1"), QStringLiteral("loyalty"), QStringLiteral("energy"),
                                        QStringLiteral("experience")};
    static const QSet<QString> hurts = {QStringLiteral("-1/-1"), QStringLiteral("stun"), QStringLiteral("poison")};
    if (helps.contains(normalizedType)) {
        return CounterWish::Most;
    }
    return hurts.contains(normalizedType) ? CounterWish::Fewest : CounterWish::Unknown;
}

namespace
{
/// Tries every order of @p lines (lines of one mode are interchangeable, so the search is over how many of each
/// are left) and returns the count the owner of the counters likes best. With no clear wish, or more lines than the
/// search covers, the fixed order is used: plus one, doubling, halving, minus one.
int applyCounterLines(const QList<rules::ReplacementSpec::CounterAmount> &lines, int count, const QString &type)
{
    using Mode = rules::ReplacementSpec::CounterAmount::Mode;
    constexpr int kModes = 5;
    constexpr int kMostLines = 12;
    QList<rules::ReplacementSpec::CounterAmount> byMode[kModes];
    for (const auto &line : lines) {
        byMode[line.mode].append(line);
    }
    const CounterWish wish = counterWish(Server_Card::normalizeCounterType(type));
    if (wish != CounterWish::Unknown && lines.size() <= kMostLines) {
        std::set<std::array<int, kModes + 1>> seen; // lines left of each mode, and the count so far
        int best = -1;
        QList<std::array<int, kModes + 1>> todo;
        std::array<int, kModes + 1> start{};
        for (int m = 0; m < kModes; ++m) {
            start[m] = int(byMode[m].size());
        }
        start[kModes] = count;
        todo.append(start);
        while (!todo.isEmpty()) {
            const std::array<int, kModes + 1> state = todo.takeLast();
            if (!seen.insert(state).second) {
                continue;
            }
            // Nothing is put on once the count is 0: the lines left no longer apply.
            bool last = true;
            for (int m = 0; m < kModes; ++m) {
                if (state[m] > 0 && state[kModes] > 0) {
                    last = false;
                    std::array<int, kModes + 1> next = state;
                    --next[m];
                    next[kModes] = byMode[m].first().apply(state[kModes]);
                    todo.append(next);
                }
            }
            if (last && (best < 0 || (wish == CounterWish::Most ? state[kModes] > best : state[kModes] < best))) {
                best = state[kModes];
            }
        }
        return best;
    }
    for (const Mode mode :
         {rules::ReplacementSpec::CounterAmount::PlusOne, rules::ReplacementSpec::CounterAmount::Twice,
          rules::ReplacementSpec::CounterAmount::HalfDown, rules::ReplacementSpec::CounterAmount::HalfUp,
          rules::ReplacementSpec::CounterAmount::MinusOne}) {
        for (const auto &line : byMode[mode]) {
            if (count <= 0) {
                return 0;
            }
            count = line.apply(count);
        }
    }
    return count;
}

/// Every `Event$ AddCounter` line that isn't inert, on a face-up permanent or held by an Effect, until @p fn returns
/// true. @p fn gets the player who controls the line, the card holding it (the Effect's source card stands in), the
/// zone it works from (empty for an Effect: its lines work wherever it is) and the line.
template <typename Fn>
void forEachCounterLine(const rules::CardScriptLibrary &library, const QList<Server_Player *> &players, Fn &&fn)
{
    Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
    if (serverrules::BoardEvalCache *cache = game ? serverrules::activeEvalCache(game, library) : nullptr) {
        serverrules::ensureReplacementIndex(*cache);
        if (!(cache->replacementEventsMask & rules::ReplacementSpec::AddCounterEvent)) {
            return;
        }
    }
    const auto isCounterLine = [](const rules::ReplacementSpec &spec) {
        return (spec.events & rules::ReplacementSpec::AddCounterEvent) && !spec.isInert();
    };
    for (Server_Player *p : players) {
        for (const Server_Card *holder : serverrules::permanentsOf(p)) {
            if (holder->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (isCounterLine(spec) && fn(p, holder, QStringLiteral("Battlefield"), spec)) {
                    return;
                }
            }
        }
    }
    if (!game) {
        return;
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        if (!source.controller || !source.face) {
            continue;
        }
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if (isCounterLine(spec) && fn(source.controller, source.card, QString(), spec)) {
                return;
            }
        }
    }
}

/// Fills what makes @p event happen: @p ability is the spell or ability on the stack, null when none does it.
void fillCause(const rules::CardScriptLibrary &library, const Server_Card *ability, rules::LineEvent &event)
{
    if (!ability || !ability->isOfferedTrigger() || ability->isOfferedAbility()) {
        event.cause = rules::LineEvent::Cause::NoTrigger;
        return;
    }
    // Read from the ability on the stack, as its resolve is: its source may be gone, or show another face by now.
    const int index = ability->getOfferedTrigger();
    rules::ScriptAbility line;
    if (index == rules::kGrantedTriggerOffer || isPrintedTriggerOffer(index)) {
        const serverrules::FaceChoice choice = serverrules::chooseFace(library, ability);
        if (!choice) {
            return;
        }
        const rules::CardFace &face = choice.script->faces[choice.face];
        line = index == rules::kGrantedTriggerOffer
                   ? grantedTriggerLineOf(face, ability->getOfferedTriggerSvar().trimmed())
                   : face.triggers.value(index);
        if (!line.isValid()) {
            return;
        }
    } // any other is made by an effect or a rule, so it comes from no keyword a line names
    event.cause = rules::LineEvent::Cause::Trigger;
    event.triggerKeyword = rules::LineFilters::keywordOfTrigger(line);
}

/// Asks @p spec's filters, held by @p holder and controlled by @p p, about @p placement.
rules::Match placementMatch(const rules::CardScriptLibrary &library,
                            const CounterPlacement &placement,
                            const Server_Player *p,
                            const Server_Card *holder,
                            const QString &holderZone,
                            const rules::ReplacementSpec &spec)
{
    if (holder != placement.card && placement.entering.contains(holder)) {
        return rules::Match::No; // CR 614.12: it is not on the battlefield yet
    }
    if (placement.byGameRule && spec.counterAmount.effectOnly) {
        return rules::Match::No;
    }
    rules::LineEvent event;
    if (!placement.counterType.contains(QLatin1Char(','))) { // a list of kinds: any of them, so not known
        event.counterType = placement.counterType;
    }
    event.unnamedCounter = placement.unnamedCounter;
    if (placement.source) {
        event.sourceIsYou = yesOrNo(placement.source == p);
    }
    fillCause(library, placement.ability, event);
    if (placement.player) {
        event.subject = rules::LineEvent::Subject::Player;
        event.subjectIsYours = yesOrNo(placement.player == p);
        return spec.filters.matches(holderZone, event);
    }
    if (!placement.card) {
        event.subject = rules::LineEvent::Subject::NewPermanent;
        if (placement.controller) {
            event.subjectIsYours = yesOrNo(placement.controller == p);
        }
        return spec.filters.matches(holderZone, event);
    }
    const Server_CardZone *zone = placement.card->getZone();
    event.onBattlefield = !zone || zone->getName() == QLatin1String(ZoneNames::TABLE);
    return spec.filters.matches(holderZone, event, [&]() {
        return serverrules::factsOf(library, placement.card, placement.controller == p, placement.card == holder);
    });
}

/// The lines the server applies to @p placement.
QList<rules::ReplacementSpec::CounterAmount> linesApplied(const rules::CardScriptLibrary &library,
                                                          const QList<Server_Player *> &players,
                                                          const CounterPlacement &placement)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    QList<rules::ReplacementSpec::CounterAmount> lines;
    forEachCounterLine(library, players,
                       [&](const Server_Player *p, const Server_Card *holder, const QString &zone,
                           const rules::ReplacementSpec &spec) {
                           if (spec.kind == rules::ReplacementSpec::CounterAmountLine &&
                               placementMatch(library, placement, p, holder, zone, spec) == rules::Match::Yes) {
                               lines.append(spec.counterAmount);
                           }
                           return false;
                       });
    return lines;
}
} // namespace

QString counterKindOf(const Server_Card *card, int id)
{
    const QString kind = card->getCounterType(id);
    return kind.isEmpty() ? Server_Card::canonicalCounterType(id) : kind;
}

CounterPlacement CounterPlacement::onCard(const Server_Card *card,
                                          const Server_Player *controller,
                                          const QString &counterType,
                                          const Server_Player *source,
                                          const Server_Card *ability)
{
    CounterPlacement out;
    out.card = card;
    out.controller = controller;
    out.counterType = counterType;
    out.source = source;
    out.ability = ability;
    return out;
}

CounterPlacement CounterPlacement::moreOf(const Server_Card *card,
                                          const Server_Player *controller,
                                          int counterId,
                                          const Server_Player *source,
                                          const Server_Card *ability)
{
    CounterPlacement out = onCard(card, controller, counterKindOf(card, counterId), source, ability);
    out.unnamedCounter = out.counterType.isEmpty();
    return out;
}

CounterPlacement CounterPlacement::onNewPermanent(const Server_Player *controller,
                                                  const QString &counterType,
                                                  const Server_Player *source,
                                                  const Server_Card *ability)
{
    return onCard(nullptr, controller, counterType, source, ability);
}

CounterPlacement CounterPlacement::onPlayer(const Server_Player *player,
                                            const QString &counterType,
                                            const Server_Player *source,
                                            const Server_Card *ability)
{
    CounterPlacement out = onCard(nullptr, nullptr, counterType, source, ability);
    out.player = player;
    return out;
}

const Server_Card *counterBlocker(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const CounterPlacement &placement)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    const Server_Card *blocker = nullptr;
    forEachCounterLine(library, players,
                       [&](const Server_Player *p, const Server_Card *holder, const QString &zone,
                           const rules::ReplacementSpec &spec) {
                           const bool applied =
                               spec.kind == rules::ReplacementSpec::CounterAmountLine && !placement.amountFixed;
                           if (applied && !placement.card && !placement.player) {
                               return false; // judged when the permanent is there and the counters are put
                           }
                           const rules::Match m = placementMatch(library, placement, p, holder, zone, spec);
                           if (m == rules::Match::Unknown || (m == rules::Match::Yes && !applied)) {
                               blocker = holder;
                           }
                           return blocker != nullptr;
                       });
    return blocker;
}

EventGateResult counterGate(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            const CounterPlacement &placement,
                            const QString &gapSource,
                            const QString &gapApi,
                            const QString &gapSite)
{
    return gateResult(game, counterBlocker(library, players, placement), gapSource, gapApi, gapSite);
}

int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const Server_Card *target,
                         const Server_Player *targetController,
                         const QString &counterType,
                         int count,
                         const Server_Player *sourceController,
                         const QSet<const Server_Card *> &entering)
{
    CounterPlacement placement = CounterPlacement::onCard(target, targetController, counterType, sourceController);
    placement.entering = entering;
    return replacedCounterCount(library, players, placement, count);
}

int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const CounterPlacement &placement,
                         int count)
{
    if (count <= 0 || !placement.card) {
        return count;
    }
    if (!serverrules::canPutCounter(placement.card, placement.counterType)) {
        return 0; // CANT-ACTION: a CantPutCounter static stops these counters entirely
    }
    return applyCounterLines(linesApplied(library, players, placement), count,
                             Server_Card::normalizeCounterType(placement.counterType));
}

int replacedPlayerCounterCount(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const Server_Player *target,
                               const QString &counterName,
                               int count,
                               const Server_Player *sourceController)
{
    if (count <= 0 || !target) {
        return count;
    }
    if (!serverrules::canPutPlayerCounter(target, counterName)) {
        return 0; // CANT-ACTION: a CantPutCounter static (ValidPlayer$) stops these counters entirely
    }
    return applyCounterLines(
        linesApplied(library, players, CounterPlacement::onPlayer(target, counterName, sourceController)), count,
        counterName);
}

KeywordDamage keywordDamageOf(const QStringList &sourceKeywords)
{
    KeywordDamage kind;
    for (const QString &keyword : sourceKeywords) {
        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
        if (name == QLatin1String("Infect")) {
            kind.minusCounters = true;
            kind.poison = true;
        } else if (name == QLatin1String("Wither")) {
            kind.minusCounters = true;
        } else if (name == QLatin1String("Lifelink")) {
            kind.lifelink = true;
        } else if (name == QLatin1String("Deathtouch")) {
            kind.deathtouch = true;
        } else if (name.section(QLatin1Char(' '), 0, 0) == QLatin1String("Protection")) {
            kind.protection = true;
        }
    }
    return kind;
}

int putMinusOneCounters(GameEventStorage &ges,
                        Server_Player *controller,
                        Server_Card *card,
                        int amount,
                        QList<ResolveUndoStep> &undoSteps)
{
    if (!controller || !card || amount <= 0) {
        return 0;
    }
    Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
    if (!table || !serverrules::onBattlefield(card) || card->getZone() != table) {
        return 0;
    }
    const QString type = QStringLiteral("M1M1");
    const int counterId = card->counterIdForType(type);
    const int before = card->getCounter(counterId);
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::CardCounter;
    step.playerId = controller->getPlayerId();
    if (!mutators::setCardCounter(ges, controller->getPlayerId(), table, card, counterId, type, before + amount,
                                  &step)) {
        return 0;
    }
    undoSteps.append(step);
    return card->getCounter(counterId) - before;
}

int putPoisonCounters(GameEventStorage &ges, Server_Player *player, int amount, QList<ResolveUndoStep> &undoSteps)
{
    if (!player || amount <= 0 || player->getPoisonCounterId() < 0) {
        return 0;
    }
    const int counterId = player->getPoisonCounterId();
    const Server_Counter *counter = player->getCounters().value(counterId, nullptr);
    if (!counter) {
        return 0;
    }
    const int before = counter->getCount();
    player->changeCounter(counterId, amount, ges);
    const int change = counter->getCount() - before;
    if (change == 0) {
        return 0;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Counter;
    step.playerId = player->getPlayerId();
    step.counterId = counterId;
    step.delta = change;
    undoSteps.append(step);
    if (Server_Game *game = player->getGame()) {
        game->notePlayerCounterEvent(player->getPlayerId(), QStringLiteral("poison"), change);
    }
    return change;
}

int replacedMillCount(const rules::CardScriptLibrary &library,
                      const QList<Server_Player *> &players,
                      const Server_Player *miller,
                      int count,
                      const Server_Card **unknownReplacer)
{
    if (count <= 0 || !miller) {
        return count;
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    int add = 0;
    int multiplier = 1;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::MillEvent) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::MillAmountLine) {
                    // A `You` line is about its holder's mill, an `Opponent` line about anyone else's, and a line
                    // with no player filter about every mill.
                    if ((spec.millAmount.you && holder != miller) || (spec.millAmount.opponent && holder == miller)) {
                        continue;
                    }
                    multiplier *= spec.millAmount.multiplier;
                    add += spec.millAmount.add;
                } else {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if ((spec.events & rules::ReplacementSpec::MillEvent) && spec.kind != rules::ReplacementSpec::Inert) {
                    unknown = unknown ? unknown : source.card; // an Effect's line is never applied
                }
            }
        }
    }
    if (unknown) {
        if (unknownReplacer) {
            *unknownReplacer = unknown;
        }
        return count;
    }
    // The milling player orders the lines; multiplying first then adding mills the fewest cards.
    return int(qMin<qint64>(qint64(count) * multiplier + add, 1000000));
}

int replacedEventBonus(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       rules::ReplacementSpec::Kind kind,
                       const Server_Card **unknownReplacer)
{
    *unknownReplacer = nullptr;
    if (!player || players.isEmpty() || !players.first()->getGame()) {
        return 0;
    }
    serverrules::BoardEvalScope evalScope(players.first()->getGame(), library);
    int add = 0;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & eventBit) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == kind) {
                    add += holder == player ? spec.eventBonus : 0; // every such line is about its holder
                } else if (holder == player ||
                           r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         serverrules::effectReplacementSources(players.first()->getGame(), library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & eventBit) && !spec.isInert()) {
                unknown = unknown ? unknown : source.card; // an Effect's line is never applied
            }
        }
    }
    if (unknown) {
        *unknownReplacer = unknown;
        return 0;
    }
    return qMin(add, 1000);
}

int replacedEventTimes(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       const Server_Card **unknownReplacer)
{
    *unknownReplacer = nullptr;
    if (!player || players.isEmpty() || !players.first()->getGame()) {
        return 1;
    }
    serverrules::BoardEvalScope evalScope(players.first()->getGame(), library);
    int times = 1;
    const Server_Card *unknown = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & eventBit) || spec.isInert()) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::RepeatEventLine) {
                    if (holder == player) { // every such line is about its holder
                        times = qMin(times * spec.repeatTimes, 64);
                    }
                } else {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         serverrules::effectReplacementSources(players.first()->getGame(), library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & eventBit) && !spec.isInert()) {
                unknown = unknown ? unknown : source.card; // an Effect's line is never applied
            }
        }
    }
    if (unknown) {
        *unknownReplacer = unknown;
        return 1;
    }
    return times;
}
} // namespace effectsupport
