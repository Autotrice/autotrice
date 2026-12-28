#include "game_state_rules.h"

namespace gamestate
{

// ---- game scalars ---------------------------------------------------------------------------------------------

bool GameScalars::operator==(const GameScalars &other) const
{
    return rsame(activePlayer, other.activePlayer) && rsame(activePhase, other.activePhase) &&
           rsame(serverUntapTurn, other.serverUntapTurn) && rsame(serverUntapKeptTapped, other.serverUntapKeptTapped) &&
           rsame(turnNumber, other.turnNumber) && rsame(dayTime, other.dayTime) &&
           rsame(enduringStory, other.enduringStory) && enduringStoryTracked == other.enduringStoryTracked &&
           rsame(startingPlayerId, other.startingPlayerId) && rsame(turnsTaken, other.turnsTaken) &&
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
    return rsame(a.attacks, b.attacks) && a.attackersConfirmed_ == b.attackersConfirmed_ &&
           a.blockersConfirmed_ == b.blockersConfirmed_ && a.blockConfirmedBy_ == b.blockConfirmedBy_ &&
           a.damageStep_ == b.damageStep_ && a.dealtFirstStrike_ == b.dealtFirstStrike_ &&
           a.tappedByDeclare_ == b.tappedByDeclare_ && rsame(a.issues_, b.issues_) &&
           a.attackOffers_ == b.attackOffers_ && a.blockOffers_ == b.blockOffers_ &&
           a.effectBlockedOffered_ == b.effectBlockedOffered_ &&
           a.effectBlockPairsOffered_ == b.effectBlockPairsOffered_ && a.putBlockingPairs_ == b.putBlockingPairs_ &&
           a.ninjutsuDefenders_ == b.ninjutsuDefenders_;
}

bool RulesAccess::sameEnterQueue(const EnterPromptQueue &a, const EnterPromptQueue &b)
{
    // The entries carry trigger events and enter plans nobody compares field by field: equal only while empty.
    return a.entries.isEmpty() && b.entries.isEmpty() && a.refusedPlans.isEmpty() && b.refusedPlans.isEmpty() &&
           a.lastBatch == b.lastBatch && a.finishingBatch == b.finishingBatch && a.advancing == b.advancing;
}

bool RulesAccess::sameBook(const serverrules::PlayPermissionBook &a, const serverrules::PlayPermissionBook &b)
{
    const auto sameList = [](const auto &x, const auto &y, auto eq) {
        if (x.size() != y.size()) {
            return false;
        }
        for (qsizetype i = 0; i < x.size(); ++i) {
            if (!eq(x.at(i), y.at(i))) {
                return false;
            }
        }
        return true;
    };
    const auto sameCast = [](const auto &x, const auto &y) {
        return x.card == y.card && x.zoneChanges == y.zoneChanges && x.sources == y.sources;
    };
    const auto sameLimit = [](const auto &x, const auto &y) {
        return x.card == y.card && x.zone == y.zone && x.zoneChanges == y.zoneChanges && x.spent == y.spent;
    };
    if (a.limitMembers.size() != b.limitMembers.size()) {
        return false;
    }
    for (auto it = a.limitMembers.constBegin(); it != a.limitMembers.constEnd(); ++it) {
        const auto other = b.limitMembers.constFind(it.key());
        if (other == b.limitMembers.constEnd() || !sameList(it.value(), other.value(), sameLimit)) {
            return false;
        }
    }
    return sameList(a.castSources, b.castSources, sameCast) && rsame(a.grants, b.grants) &&
           a.lastEpoch == b.lastEpoch && a.lastLimitGroup == b.lastLimitGroup && rsame(a.spendOffers, b.spendOffers) &&
           rsame(a.castSpends, b.castSpends) && rsame(a.exileOffers, b.exileOffers) &&
           rsame(a.castKeywords, b.castKeywords) && a.lastCastKeyword == b.lastCastKeyword && a.sent == b.sent &&
           a.liveGroups == b.liveGroups && a.limitBudget == b.limitBudget;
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
#define GAMESTATE_RESTORE_GROUP(g)                                                                                     \
    if (state.g) {                                                                                                     \
        RuleFields::g(r) = *state.g;                                                                                   \
    }
    GAMESTATE_RULE_GROUPS(GAMESTATE_RESTORE_GROUP)
#undef GAMESTATE_RESTORE_GROUP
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
