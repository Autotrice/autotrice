#include "game_state_rules.h"

#include "effect_duration.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_player.h"

#include <libcockatrice/utility/zone_names.h>

namespace gamestate
{

// ---- game scalars ---------------------------------------------------------------------------------------------

bool GameScalars::operator==(const GameScalars &other) const
{
    // Binds every field, so one added or removed fails to compile here: compare it below.
    [[maybe_unused]] const auto &[activePlayer_, activePhase_, serverUntapTurn_, serverUntapKeptTapped_, turnNumber_,
                                  dayTime_, enduringStory_, enduringStoryTracked_, startingPlayerId_,
                                  pregameStartingPlayerId_, turnsTaken_, rolledFirstPlayer_, turnOrderReversed_,
                                  pendingTriggerEvents_, staticOfferQueue_] = *this;
    return rsame(activePlayer, other.activePlayer) && rsame(activePhase, other.activePhase) &&
           rsame(serverUntapTurn, other.serverUntapTurn) && rsame(serverUntapKeptTapped, other.serverUntapKeptTapped) &&
           rsame(turnNumber, other.turnNumber) && rsame(dayTime, other.dayTime) &&
           rsame(enduringStory, other.enduringStory) && enduringStoryTracked == other.enduringStoryTracked &&
           rsame(startingPlayerId, other.startingPlayerId) &&
           rsame(pregameStartingPlayerId, other.pregameStartingPlayerId) && rsame(turnsTaken, other.turnsTaken) &&
           rsame(rolledFirstPlayer, other.rolledFirstPlayer) && rsame(turnOrderReversed, other.turnOrderReversed) &&
           rsame(pendingTriggerEvents, other.pendingTriggerEvents) && rsame(staticOfferQueue, other.staticOfferQueue);
}

GameScalars RulesAccess::captureGame(const Server_Game &game)
{
    GameScalars s;
    s.activePlayer = game.activePlayer;
    s.activePhase = game.activePhase;
    s.serverUntapTurn = game.serverUntapTurn;
    s.serverUntapKeptTapped = game.serverUntapKeptTapped;
    s.turnNumber = game.turnNumber;
    s.dayTime = int(game.dayTime);
    s.enduringStory = game.enduringStory;
    s.enduringStoryTracked = game.enduringStoryTracked;
    s.startingPlayerId = game.startingPlayerId;
    s.pregameStartingPlayerId = game.pregameStartingPlayerId;
    s.turnsTaken = game.turnsTaken;
    s.rolledFirstPlayer = game.rolledFirstPlayer;
    s.turnOrderReversed = game.turnOrderReversed;
    s.pendingTriggerEvents = game.pendingTriggerEvents;
    s.staticOfferQueue = game.staticOfferQueue;
    return s;
}

void RulesAccess::restoreGame(Server_Game &game, const GameScalars &s)
{
    game.activePlayer = s.activePlayer;
    game.activePhase = s.activePhase;
    game.serverUntapTurn = s.serverUntapTurn;
    game.serverUntapKeptTapped = s.serverUntapKeptTapped;
    game.turnNumber = s.turnNumber;
    game.dayTime = Server_Game::DayTime(s.dayTime);
    game.enduringStory = s.enduringStory;
    game.enduringStoryTracked = s.enduringStoryTracked;
    game.startingPlayerId = s.startingPlayerId;
    game.pregameStartingPlayerId = s.pregameStartingPlayerId;
    game.turnsTaken = s.turnsTaken;
    game.rolledFirstPlayer = s.rolledFirstPlayer;
    game.turnOrderReversed = s.turnOrderReversed;
    game.pendingTriggerEvents = s.pendingTriggerEvents;
    game.staticOfferQueue = s.staticOfferQueue;
}

GameScalars captureGameScalars(const Server_Game *game)
{
    return RulesAccess::captureGame(*game);
}

void restoreGameScalars(Server_Game *game, const GameScalars &state)
{
    RulesAccess::restoreGame(*game, state);
}

// ---- classes only a friend can read -------------------------------------------------------------------------------

bool RulesAccess::sameCombat(const CombatState &a, const CombatState &b)
{
    // Binds every field, so one added or removed fails to compile here.
    const auto fields = [](const CombatState &x) {
        [[maybe_unused]] const auto &[attacks, attackersConfirmed, blockersConfirmed, blockConfirmedBy, damageStep,
                                      dealtFirstStrike, tappedByDeclare, attackRequirementsAtConfirm, issues,
                                      attackOffers, blockOffers, effectBlockedOffered, effectBlockPairsOffered,
                                      putBlockingPairs, ninjutsuDefenders] = x;
        return std::tie(attacks, attackersConfirmed, blockersConfirmed, blockConfirmedBy, damageStep, dealtFirstStrike,
                        tappedByDeclare, attackRequirementsAtConfirm, issues, attackOffers, blockOffers,
                        effectBlockedOffered, effectBlockPairsOffered, putBlockingPairs, ninjutsuDefenders);
    };
    return rsame(fields(a), fields(b));
}

bool RulesAccess::sameEnterQueue(const EnterPromptQueue &a, const EnterPromptQueue &b)
{
    // Binds every field, so one added or removed fails to compile here. The entries carry trigger events, enter plans
    // and turn-up answers nobody compares field by field: equal only while empty.
    [[maybe_unused]] const auto &[entries, turnUps, refusedPlans, lastBatch, finishingBatch, advancing] = a;
    return a.entries.isEmpty() && b.entries.isEmpty() && a.refusedPlans.isEmpty() && b.refusedPlans.isEmpty() &&
           a.turnUps.isEmpty() && b.turnUps.isEmpty() && a.lastBatch == b.lastBatch &&
           a.finishingBatch == b.finishingBatch && a.advancing == b.advancing;
}

bool RulesAccess::sameBook(const serverrules::PlayPermissionBook &a, const serverrules::PlayPermissionBook &b)
{
    // Binds every field, so one added or removed fails to compile here. sent and lastEpoch only say what clients were
    // last told / when the book was last pruned, not game state.
    const auto fields = [](const serverrules::PlayPermissionBook &x) {
        [[maybe_unused]] const auto &[castSources, grants, lastEpoch, lastLimitGroup, spendOffers, castSpends,
                                      exileOffers, castKeywords, lastCastKeyword, sent, liveGroups, limitBudget,
                                      limitMembers] = x;
        return std::tie(castSources, grants, lastLimitGroup, spendOffers, castSpends, exileOffers, castKeywords,
                        lastCastKeyword, liveGroups, limitBudget, limitMembers);
    };
    return rsame(fields(a), fields(b));
}

void RulesAccess::restoreBook(serverrules::PlayPermissionBook &book,
                              const serverrules::PlayPermissionBook &state,
                              const QHash<int, QByteArray> &sent)
{
    book = state;
    book.sent = sent;
}

QHash<int, QByteArray> RulesAccess::sentOf(const serverrules::PlayPermissionBook &book)
{
    return book.sent;
}

// ---- the rules groups -----------------------------------------------------------------------------------------

namespace
{
template <class G> bool sameGroup(const std::optional<G> &a, const std::optional<G> &b)
{
    return rsame(a, b);
}

/// Turn histories are copy-on-write, so a replayed command makes an equal history a new pointer. The identity
/// comparison used for diffs is enough there; the full state comparison compares their contents.
bool sameHistoryGroup(const std::optional<historyGroup> &a, const std::optional<historyGroup> &b)
{
    if (!a || !b) {
        return !a && !b;
    }
    const auto sameHistory = [](const auto &x, const auto &y) { return x.get() == y.get() || (x && y && *x == *y); };
    return sameHistory(std::get<0>(*a), std::get<0>(*b)) && sameHistory(std::get<1>(*a), std::get<1>(*b)) &&
           sameHistory(std::get<2>(*a), std::get<2>(*b)) && rsame(std::get<3>(*a), std::get<3>(*b)) &&
           rsame(std::get<4>(*a), std::get<4>(*b)) && rsame(std::get<5>(*a), std::get<5>(*b));
}

template <class G> bool sameGroupForSnapshot(const std::optional<G> &a, const std::optional<G> &b)
{
    if constexpr (std::is_same_v<G, historyGroup>) {
        return sameHistoryGroup(a, b);
    } else {
        return sameGroup(a, b);
    }
}
} // namespace

std::shared_ptr<const RulesCapture> captureRules(const Server_Game *game)
{
    const RulesAccess::RulesState &r = RulesAccess::rulesOf(*game);
    auto capture = std::make_shared<RulesCapture>();
#define GAMESTATE_CAPTURE_GROUP(g) capture->g.emplace(RuleFields::g(r));
    GAMESTATE_RULE_GROUPS(GAMESTATE_CAPTURE_GROUP)
#undef GAMESTATE_CAPTURE_GROUP
    return capture;
}

bool sameRules(const RulesCapture &a, const RulesCapture &b)
{
#define GAMESTATE_SAME_GROUP(g)                                                                                        \
    if (!sameGroupForSnapshot(a.g, b.g)) {                                                                             \
        return false;                                                                                                  \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_SAME_GROUP)
#undef GAMESTATE_SAME_GROUP
    return true;
}

std::shared_ptr<const RulesCapture> remainingRuleGroups(const RulesCapture &before, const GameStateSnapshot &snapshot)
{
    if (!snapshot.rules) {
        return std::make_shared<const RulesCapture>(before);
    }
    const RulesCapture &now = *snapshot.rules;
    // Tokens undone by their steps are made again as new objects under the same id; a remembered token pointer from
    // the before-state points at the old object then. Point it at its replacement before comparing or writing back.
    const auto remapRemembered = [&snapshot](RememberedObject object) {
        if (!object.card || snapshot.cards.contains(const_cast<Server_Card *>(object.card))) {
            return object;
        }
        for (auto it = snapshot.zones.constBegin(); it != snapshot.zones.constEnd(); ++it) {
            if (it.key().second != object.zone) {
                continue;
            }
            for (Server_Card *card : it.value().cards) {
                if (card->getId() == object.cardId && card->getDestroyOnZoneChange()) {
                    return recordObject(card);
                }
            }
        }
        return object;
    };
    std::optional<effectsGroup> effectsBefore = before.effects;
    if (effectsBefore) {
        for (EffectStatic &entry : std::get<0>(*effectsBefore)) {
            for (RememberedObject &object : entry.remembered) {
                object = remapRemembered(object);
            }
            for (RememberedObject &object : entry.imprinted) {
                object = remapRemembered(object);
            }
        }
    }
    auto remaining = std::make_shared<RulesCapture>();
    bool any = false;
#define GAMESTATE_REMAINING_GROUP(g)                                                                                   \
    if (before.g && (!now.g || !sameGroup(before.g, now.g))) {                                                         \
        remaining->g = before.g;                                                                                       \
        any = true;                                                                                                    \
    }
    GAMESTATE_REMAINING_GROUP(stack)
    GAMESTATE_REMAINING_GROUP(prompts)
    GAMESTATE_REMAINING_GROUP(turn)
    if (effectsBefore && (!now.effects || !sameGroup(effectsBefore, now.effects))) {
        remaining->effects = effectsBefore;
        any = true;
    }
    GAMESTATE_REMAINING_GROUP(moments)
    GAMESTATE_REMAINING_GROUP(marks)
    GAMESTATE_REMAINING_GROUP(history)
    if (before.turnBack) {
        remaining->turnBack = before.turnBack;
        any = true;
    }
    return any ? std::shared_ptr<const RulesCapture>(remaining) : nullptr;
}

namespace
{
template <class T> T reconcileField(const T &before, const T &after, const T &base, const T &now)
{
    if (rsame(now, before)) {
        return now;
    }
    if (rsame(now, after) && rsame(base, after)) {
        return before;
    }
    if (!rsame(base, now)) {
        return now; // a hand-written step changed it; its result is kept
    }
    if (!rsame(base, after)) {
        return now; // it changed after the record; keep the later value
    }
    return before;
}

/// The same end-of-turn buff at two moments: its stamp, and operator==. A buff whose permanent has changed
/// battlefields names it by a new id at each place, so two that share the first place they had name the same one.
bool sameStampedBuff(const EndOfTurnBuff &a, const EndOfTurnBuff &b)
{
    if (a.timestamp != b.timestamp) {
        return false;
    }
    EndOfTurnBuff moved = a;
    if (a.recordedCardId >= 0 && a.recordedPlayerId == b.recordedPlayerId && a.recordedCardId == b.recordedCardId) {
        moved.targetPlayerId = b.targetPlayerId;
        moved.targetCardId = b.targetCardId;
    }
    return moved == b;
}

/// End-of-turn buffs come from many actions, so the list is not put back as a whole: what the record did to it (from
/// @p before to @p after) is taken back out of @p now, and what later play did stays.
QList<EndOfTurnBuff>
takeBackBuffs(const QList<EndOfTurnBuff> &before, const QList<EndOfTurnBuff> &after, const QList<EndOfTurnBuff> &now)
{
    const auto find = [](QList<EndOfTurnBuff> &in, const EndOfTurnBuff &buff) {
        return std::find_if(in.begin(), in.end(),
                            [&](const EndOfTurnBuff &each) { return sameStampedBuff(each, buff); });
    };
    QList<EndOfTurnBuff> added = after;
    QList<QPair<qsizetype, EndOfTurnBuff>> gone; // what the record changed or removed, with its place
    for (qsizetype i = 0; i < before.size(); ++i) {
        if (const auto it = find(added, before[i]); it != added.end()) {
            added.erase(it);
        } else {
            gone.append({i, before[i]});
        }
    }
    QList<EndOfTurnBuff> result = now;
    QList<QPair<qsizetype, EndOfTurnBuff>> removed; // restored last, once the record's additions are out
    for (const auto &[place, was] : gone) {
        const auto changed = std::find_if(added.begin(), added.end(), [&](const EndOfTurnBuff &each) {
            return each.timestamp == was.timestamp && each.sourceName == was.sourceName && each.sameSubjectAs(was);
        });
        if (changed == added.end()) {
            removed.append({place, was});
            continue;
        }
        // Changed by the record: put back unless later play changed or removed it again.
        if (const auto held = find(result, *changed); held != result.end()) {
            *held = was;
        }
        added.erase(changed);
    }
    for (const EndOfTurnBuff &buff : added) {
        if (const auto it = find(result, buff); it != result.end()) {
            result.erase(it);
        }
    }
    for (const auto &[place, was] : removed) {
        // The record's own undo steps may have put it back already, under a new stamp (a used prevention shield).
        if (result.count(was) < before.count(was)) {
            result.insert(std::min(place, result.size()), was);
        }
    }
    return result;
}

/// History is not edited by the hand-written steps (takeResolveRecord leaves it to reconcile when the record has a
/// delta), so a field with no change since the record goes back even if a step touched the shared history pointer.
template <class T> T reconcileHistoryField(const T &before, const T &after, const T &base, const T &now)
{
    if (rsame(now, before)) {
        return now;
    }
    if (rsame(base, after)) {
        return before;
    }
    return now;
}

template <class G, size_t... I>
G pickGroup(const G &before, const G &after, const G &base, const G &now, std::index_sequence<I...>)
{
    return G(reconcileField(std::get<I>(before), std::get<I>(after), std::get<I>(base), std::get<I>(now))...);
}

template <class T> T reconcileTurnHistoryField(const T &before, const T &after, const T &base, const T &now)
{
    if (rsame(now, before)) {
        return now;
    }
    if (!rsame(before, after)) {
        if constexpr (std::is_same_v<T, std::shared_ptr<rules::TurnHistory>>) {
            if (before && now) {
                // Attacks and blocks declared since the resolve stay declared.
                auto restored = std::make_shared<rules::TurnHistory>(*before);
                restored->keepDeclarationsOf(*now);
                return restored;
            }
        }
        return before; // the record changed the turn's history: undo puts that history back as takeResolveRecord did
    }
    if (rsame(base, after)) {
        return before;
    }
    return now;
}

template <class G, size_t... I>
G pickHistoryGroup(const G &before, const G &after, const G &base, const G &now, std::index_sequence<I...>)
{
    return G(
        (I == 0
             ? reconcileTurnHistoryField(std::get<I>(before), std::get<I>(after), std::get<I>(base), std::get<I>(now))
             : reconcileHistoryField(std::get<I>(before), std::get<I>(after), std::get<I>(base), std::get<I>(now)))...);
}

static_assert(std::is_same_v<std::tuple_element_t<0, marksGroup>, serverrules::PlayPermissionBook>,
              "RuleFields::marks index 0 must be playBook for pickMarksGroup");

template <class G, size_t... I>
G pickMarksGroup(const G &before, const G &after, const G &base, const G &now, std::index_sequence<I...>)
{
    const auto pick = [&](auto idx) {
        constexpr size_t K = decltype(idx)::value;
        if constexpr (K == 0) {
            return RulesAccess::reconcileBook(std::get<K>(before), std::get<K>(after), std::get<K>(base),
                                              std::get<K>(now));
        } else {
            return reconcileField(std::get<K>(before), std::get<K>(after), std::get<K>(base), std::get<K>(now));
        }
    };
    return G(pick(std::integral_constant<size_t, I>{})...);
}

int lastMomentId(const RulesCapture &rules)
{
    if (!rules.moments) {
        return -1;
    }
    const auto &moments = std::get<0>(*rules.moments);
    return moments.isEmpty() ? -1 : moments.last().id;
}

bool expiredSince(const serverrules::Duration &duration, const QList<PassedMoment> &moments, int from)
{
    using serverrules::DurationMoment;
    return std::any_of(moments.cbegin(), moments.cend(), [&](const PassedMoment &at) {
        return at.id >= from && !at.isDuty && !at.takenBack &&
               serverrules::expiredAt(duration, {static_cast<DurationMoment::Kind>(at.kind), at.playerId, at.turn});
    });
}

bool effectLapsedSince(EffectStatic &effect, const QList<PassedMoment> &moments, int from)
{
    using serverrules::DurationMoment;
    bool turnEnds = false;
    for (const PassedMoment &at : moments) {
        if (at.id < from || at.isDuty || at.takenBack) {
            continue;
        }
        const auto kind = static_cast<DurationMoment::Kind>(at.kind);
        effect.armed = effect.armed || (effect.delayed && turnEnds && kind != DurationMoment::TurnEnd);
        turnEnds = kind == DurationMoment::TurnEnd;
        if ((!turnEnds || !effect.delayed || effect.armed) &&
            serverrules::expiredAt(effect.duration, {kind, at.playerId, at.turn})) {
            return true;
        }
    }
    effect.armed = effect.armed || (effect.delayed && turnEnds);
    return false;
}

bool dutyDueSince(const EndStepDuty &duty, const QList<PassedMoment> &moments, int afterLast)
{
    bool madeInEndStep = duty.madeInEndStep;
    for (const PassedMoment &at : moments) {
        if (at.id <= afterLast || at.takenBack) {
            continue;
        }
        madeInEndStep = madeInEndStep && !at.again;
        if (!at.isDuty) {
            if (at.kind == serverrules::DurationMoment::TurnEnd) {
                madeInEndStep = false;
            }
            continue;
        }
        const auto moment = static_cast<DutyMoment>(at.kind);
        const bool endStep = !madeInEndStep && (moment == DutyMoment::EndStep || moment == DutyMoment::TurnEnded);
        bool due = false;
        switch (duty.when()) {
            case EndStepDuty::When::EndStep:
                due = endStep;
                break;
            case EndStepDuty::When::YourEndStep:
                due = endStep && duty.creatorId == at.playerId;
                break;
            case EndStepDuty::When::EndOfCombat:
                due = moment == DutyMoment::EndOfCombat;
                break;
            case EndStepDuty::When::YourUpkeep:
                due = moment == DutyMoment::Upkeep && duty.creatorId == at.playerId;
                break;
            case EndStepDuty::When::Upkeep:
                due = moment == DutyMoment::Upkeep;
                break;
            case EndStepDuty::When::Cleanup:
                due = moment == DutyMoment::TurnEnded;
                break;
        }
        if (due) {
            return true;
        }
    }
    return false;
}

/// Puts back only the stack objects the entry changed: removes the ones it added and inserts the ones it took away,
/// keeping newer objects on the stack. @p before and @p after are the stack order at the two ends of the entry.
QList<StackRef>
restoreStackOrder(const QList<StackRef> &current, const QList<StackRef> &before, const QList<StackRef> &after)
{
    QList<StackRef> added;
    QList<StackRef> removed;
    for (const StackRef &ref : after) {
        if (!before.contains(ref)) {
            added.append(ref);
        }
    }
    for (const StackRef &ref : before) {
        if (!after.contains(ref)) {
            removed.append(ref);
        }
    }
    QList<StackRef> withoutAdded;
    for (const StackRef &ref : current) {
        if (!added.contains(ref)) {
            withoutAdded.append(ref);
        }
    }
    const auto activeBefore = [&](const StackRef &ref) { return withoutAdded.contains(ref) || removed.contains(ref); };
    QList<StackRef> orderedBefore;
    QHash<QPair<int, int>, int> beforeIndex;
    for (const StackRef &ref : before) {
        if (activeBefore(ref)) {
            beforeIndex.insert({ref.playerId, ref.cardId}, orderedBefore.size());
            orderedBefore.append(ref);
        }
    }
    QList<QList<StackRef>> newerAtGap(orderedBefore.size() + 1);
    int seenBefore = 0;
    for (const StackRef &ref : withoutAdded) {
        const auto it = beforeIndex.constFind({ref.playerId, ref.cardId});
        if (it != beforeIndex.constEnd()) {
            seenBefore = std::max(seenBefore, it.value() + 1);
        } else {
            newerAtGap[qBound(0, seenBefore, int(newerAtGap.size()) - 1)].append(ref);
        }
    }
    QList<StackRef> result;
    for (int gap = 0; gap <= orderedBefore.size(); ++gap) {
        result.append(newerAtGap.at(gap));
        if (gap < orderedBefore.size()) {
            result.append(orderedBefore.at(gap));
        }
    }
    return result;
}
} // namespace

serverrules::PlayPermissionBook RulesAccess::reconcileBook(const serverrules::PlayPermissionBook &before,
                                                           const serverrules::PlayPermissionBook &after,
                                                           const serverrules::PlayPermissionBook &base,
                                                           const serverrules::PlayPermissionBook &now)
{
    // Binds every field, so one added or removed fails to compile here: reconcile each game-state field independently
    // so read-side updates (such as fillPlayState() writing spendOffers/exileOffers/liveGroups) do not suppress rolling
    // back unrelated fields like grants. sent and lastEpoch are live bookkeeping and stay at now.
    [[maybe_unused]] const auto &[castSources_, grants_, lastEpoch_, lastLimitGroup_, spendOffers_, castSpends_,
                                  exileOffers_, castKeywords_, lastCastKeyword_, sent_, liveGroups_, limitBudget_,
                                  limitMembers_] = before;
    serverrules::PlayPermissionBook out = now;
    out.castSources = reconcileField(before.castSources, after.castSources, base.castSources, now.castSources);
    out.grants = reconcileField(before.grants, after.grants, base.grants, now.grants);
    out.lastLimitGroup =
        reconcileField(before.lastLimitGroup, after.lastLimitGroup, base.lastLimitGroup, now.lastLimitGroup);
    out.spendOffers = reconcileField(before.spendOffers, after.spendOffers, base.spendOffers, now.spendOffers);
    out.castSpends = reconcileField(before.castSpends, after.castSpends, base.castSpends, now.castSpends);
    out.exileOffers = reconcileField(before.exileOffers, after.exileOffers, base.exileOffers, now.exileOffers);
    out.castKeywords = reconcileField(before.castKeywords, after.castKeywords, base.castKeywords, now.castKeywords);
    out.lastCastKeyword =
        reconcileField(before.lastCastKeyword, after.lastCastKeyword, base.lastCastKeyword, now.lastCastKeyword);
    out.liveGroups = reconcileField(before.liveGroups, after.liveGroups, base.liveGroups, now.liveGroups);
    out.limitBudget = reconcileField(before.limitBudget, after.limitBudget, base.limitBudget, now.limitBudget);
    out.limitMembers = reconcileField(before.limitMembers, after.limitMembers, base.limitMembers, now.limitMembers);
    return out;
}

std::shared_ptr<const RulesCapture> reconcileRuleGroups(const RulesCapture &before,
                                                        const RulesCapture &after,
                                                        const RulesCapture &base,
                                                        const RulesCapture &now)
{
    auto out = std::make_shared<RulesCapture>();
    bool any = false;
    const int afterLast = lastMomentId(after);
    const QList<PassedMoment> nowMoments = now.moments ? std::get<0>(*now.moments) : QList<PassedMoment>();
#define RECONCILE_RULE_GROUP(g)                                                                                        \
    if (before.g && after.g && base.g && now.g) {                                                                      \
        const g##Group target =                                                                                        \
            pickGroup(*before.g, *after.g, *base.g, *now.g, std::make_index_sequence<std::tuple_size_v<g##Group>>{});  \
        if (!rsame(target, *now.g)) {                                                                                  \
            out->g = target;                                                                                           \
            any = true;                                                                                                \
        }                                                                                                              \
    }
    if (before.stack && after.stack && base.stack && now.stack) {
        stackGroup target = pickGroup(*before.stack, *after.stack, *base.stack, *now.stack,
                                      std::make_index_sequence<std::tuple_size_v<stackGroup>>{});
        const QList<StackRef> &beforeOrder = std::get<0>(*before.stack);
        const QList<StackRef> &afterOrder = std::get<0>(*after.stack);
        const QList<StackRef> &nowOrder = std::get<0>(*now.stack);
        // Never suppress a pending Event_StackChanged raised before reconcile ran.
        std::get<1>(target) = std::get<1>(target) || std::get<1>(*now.stack);
        // CardEffectResolver::undo() moves the resolved spell back onto the stack and calls setStackSlot() before
        // reconcile runs, so baseOrder != nowOrder even when nothing external touched the stack. Reconcile stackOrder
        // structurally by removing what this record added and restoring what it removed (keeping newer stack objects,
        // while restoreRules() filters against the post-writeBack stack zones).
        const QList<StackRef> targetOrder =
            rsame(beforeOrder, afterOrder) ? nowOrder : restoreStackOrder(nowOrder, beforeOrder, afterOrder);
        if (!rsame(targetOrder, nowOrder)) {
            std::get<0>(target) = beforeOrder;
            std::get<1>(target) = true;
            out->stack = target;
            out->stackOrderAfter = afterOrder;
            any = true;
        } else if (!rsame(target, *now.stack)) {
            out->stack = target;
            any = true;
        }
    }
    if (before.prompts && after.prompts && base.prompts && now.prompts) {
        promptsGroup target = pickGroup(*before.prompts, *after.prompts, *base.prompts, *now.prompts,
                                        std::make_index_sequence<std::tuple_size_v<promptsGroup>>{});
        // An answered question is gone: undoing its record must not put the old prompt (or the queue that would open
        // it again) back on the game. What waits now (an undo while a paused resolve waits) is kept as it is.
        std::get<0>(target) = std::get<0>(*now.prompts);
        std::get<6>(target) = std::get<6>(*now.prompts);
        if (!rsame(target, *now.prompts)) {
            out->prompts = target;
            any = true;
        }
    }
    RECONCILE_RULE_GROUP(turn)
    RECONCILE_RULE_GROUP(moments)
    if (before.marks && after.marks && base.marks && now.marks) {
        const marksGroup target = pickMarksGroup(*before.marks, *after.marks, *base.marks, *now.marks,
                                                 std::make_index_sequence<std::tuple_size_v<marksGroup>>{});
        if (!rsame(target, *now.marks)) {
            out->marks = target;
            any = true;
        }
    }
    if (before.history && after.history && base.history && now.history) {
        const historyGroup target = pickHistoryGroup(*before.history, *after.history, *base.history, *now.history,
                                                     std::make_index_sequence<std::tuple_size_v<historyGroup>>{});
        if (!rsame(target, *now.history)) {
            out->history = target;
            any = true;
        }
    }
    if (before.effects && after.effects && base.effects && now.effects) {
        effectsGroup target = pickGroup(*before.effects, *after.effects, *base.effects, *now.effects,
                                        std::make_index_sequence<std::tuple_size_v<effectsGroup>>{});
        const QList<PassedMoment> effectiveMoments = out->moments ? std::get<0>(*out->moments) : nowMoments;
        const int effectsFrom = after.moments ? std::get<1>(*after.moments) : 0;
        const int controlFrom = after.moments ? std::get<2>(*after.moments) : 0;
        auto &statics = std::get<0>(target);
        statics.removeIf([&](const EffectStatic &effect) {
            EffectStatic probe = effect;
            return effectLapsedSince(probe, effectiveMoments, effectsFrom);
        });
        auto &buffs = std::get<3>(target);
        buffs = takeBackBuffs(std::get<3>(*before.effects), std::get<3>(*after.effects), std::get<3>(*now.effects));
        buffs.removeIf(
            [&](const EndOfTurnBuff &buff) { return expiredSince(buff.duration, effectiveMoments, effectsFrom); });
        auto &controls = std::get<5>(target);
        controls.removeIf([&](const ControlEffect &control) {
            return expiredSince(control.duration, effectiveMoments, controlFrom);
        });
        const auto stillPending = [&now](const EndStepDuty &duty) {
            if (!now.effects) {
                return false;
            }
            const auto sameDuty = [&duty](const EndStepDuty &each) { return rsame(each, duty); };
            const auto &dutiesNow = std::get<7>(*now.effects);
            const auto &unearthsNow = std::get<8>(*now.effects);
            return std::any_of(dutiesNow.cbegin(), dutiesNow.cend(), sameDuty) ||
                   std::any_of(unearthsNow.cbegin(), unearthsNow.cend(), sameDuty);
        };
        auto &duties = std::get<7>(target);
        duties.removeIf([&](const EndStepDuty &duty) {
            return dutyDueSince(duty, effectiveMoments, afterLast) && !stillPending(duty);
        });
        auto &unearths = std::get<8>(target);
        unearths.removeIf([&](const EndStepDuty &duty) {
            return dutyDueSince(duty, effectiveMoments, afterLast) && !stillPending(duty);
        });
        if (!rsame(target, *now.effects)) {
            out->effects = std::move(target);
            any = true;
        }
    }
#undef RECONCILE_RULE_GROUP
    return any ? std::shared_ptr<const RulesCapture>(out) : nullptr;
}

std::shared_ptr<const RulesCapture> mergedRules(const RulesCapture &first, const RulesCapture &second)
{
    auto merged = std::make_shared<RulesCapture>();
    bool any = false;
#define GAMESTATE_MERGE_GROUP(g)                                                                                       \
    if (first.g) {                                                                                                     \
        merged->g = first.g;                                                                                           \
        any = true;                                                                                                    \
    } else if (second.g) {                                                                                             \
        merged->g = second.g;                                                                                          \
        any = true;                                                                                                    \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_MERGE_GROUP)
#undef GAMESTATE_MERGE_GROUP
    if (first.turnBack) {
        merged->turnBack = first.turnBack;
        any = true;
    } else if (second.turnBack) {
        merged->turnBack = second.turnBack;
        any = true;
    }
    if (second.stackOrderAfter) {
        merged->stackOrderAfter = second.stackOrderAfter;
        any = true;
    } else if (first.stackOrderAfter) {
        merged->stackOrderAfter = first.stackOrderAfter;
        any = true;
    }
    return any ? std::shared_ptr<const RulesCapture>(merged) : nullptr;
}

std::shared_ptr<const RulesCapture> diffRules(const RulesCapture &before, const RulesCapture &after, bool turnMoved)
{
    auto delta = std::make_shared<RulesCapture>();
    bool any = false;
#define GAMESTATE_DIFF_GROUP(g)                                                                                        \
    if (!sameGroup(before.g, after.g)) {                                                                               \
        delta->g = before.g;                                                                                           \
        any = true;                                                                                                    \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_DIFF_GROUP)
#undef GAMESTATE_DIFF_GROUP
    if (delta->stack && before.stack && after.stack) {
        delta->stackOrderAfter = std::get<0>(*after.stack);
    }
    if (turnMoved && before.effects && before.moments && after.moments) {
        const QList<PassedMoment> &passed = std::get<0>(*after.moments);
        delta->turnBack =
            RulesCapture::TurnBack{*before.effects, *before.moments, passed.isEmpty() ? -1 : passed.last().id};
        any = true;
    }
    return any ? std::shared_ptr<const RulesCapture>(delta) : nullptr;
}

void restoreRules(Server_Game *game, const RulesCapture &state)
{
    RulesAccess::RulesState &r = RulesAccess::rulesOf(*game);
    // A moment an undone record took back is no reason: that record gave back what had ended.
    const bool turnBack =
        state.turnBack && std::any_of(r.passedMoments.cbegin(), r.passedMoments.cend(), [&state](const auto &moment) {
            return !moment.takenBack && moment.id > state.turnBack->lastMoment;
        });
    if (turnBack) {
        RuleFields::effects(r) = state.turnBack->effects;
        RuleFields::moments(r) = state.turnBack->moments;
    }
    const QList<StackRef> stackBefore = r.stackOrder;
    const QHash<int, QByteArray> liveSent = RulesAccess::sentOf(r.playBook);
#define GAMESTATE_RESTORE_GROUP(g)                                                                                     \
    if (state.g) {                                                                                                     \
        RuleFields::g(r) = *state.g;                                                                                   \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_RESTORE_GROUP)
#undef GAMESTATE_RESTORE_GROUP
    if (state.stack && state.stackOrderAfter) {
        const QList<StackRef> restored =
            restoreStackOrder(stackBefore, std::get<0>(*state.stack), *state.stackOrderAfter);
        QList<StackRef> present;
        for (const StackRef &ref : restored) {
            const auto *player = qobject_cast<const Server_Player *>(game->getPlayers().value(ref.playerId, nullptr));
            const Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
            bool onStack = false;
            for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                if (card->getId() == ref.cardId) {
                    onStack = true;
                    break;
                }
            }
            if (onStack) {
                present.append(ref);
            }
        }
        r.stackOrder = present;
    }
    if (state.marks) {
        RulesAccess::restoreBook(r.playBook, std::get<0>(*state.marks), liveSent);
    }
    if (!turnBack && !(state.turnBack && state.effects)) {
        return;
    }
    // A creature that is still gone, sacrificed for mana, has its duty on that record. The exile of an unearthed one is
    // not on it, but waits for the card as it does whenever that leaves (Server_Game::noteCardEntered).
    for (int i = int(r.endStepDuties.size()) - 1; i >= 0; --i) {
        if (!game->endStepDutyCard(r.endStepDuties.at(i))) {
            const EndStepDuty duty = r.endStepDuties.takeAt(i);
            if (duty.source == QLatin1String(Server_Game::UNEARTH_DUTY)) {
                r.departedUnearths.append(duty);
            }
        }
    }
}

QStringList differingRuleGroups(const RulesCapture &a, const RulesCapture &b)
{
    QStringList names;
#define GAMESTATE_NAME_GROUP(g)                                                                                        \
    if (!sameGroup(a.g, b.g)) {                                                                                        \
        names.append(QStringLiteral(#g));                                                                              \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_NAME_GROUP)
#undef GAMESTATE_NAME_GROUP
    return names;
}

} // namespace gamestate
