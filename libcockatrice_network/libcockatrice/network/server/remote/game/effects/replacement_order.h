// F2-1: the order of replacement effects that apply to one event (MTG 616.1). Header only and knows nothing about
// cards: the caller supplies the state of the event, its lines and four small functions. Every order of the lines is
// tried; if one result is at least as good as every other for the choosing player it is used, otherwise the caller
// refuses (later: asks). Each line applies at most once per event (CR 614.5). Kept out of every CMake HEADERS list.

#ifndef REPLACEMENT_ORDER_H
#define REPLACEMENT_ORDER_H

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <functional>

namespace effectsupport
{

/// Whether a line applies to the event as it currently stands. Unknown: the caller can't tell, so the event stays
/// manual.
enum class Applicability
{
    No,
    Yes,
    Unknown
};

/// States visited before the search gives up (the event then stays manual).
constexpr int MAX_ORDER_STATES = 2000;

template <typename State> struct OrderResult
{
    enum class Kind
    {
        Unique,  ///< @c state is at least as good as every other result
        Choice,  ///< no result is best: @c states holds each distinct result once
        Unknown, ///< line @c unknownLine could not be judged
        TooMany  ///< more than MAX_ORDER_STATES states
    };
    Kind kind = Kind::Unique;
    State state{};
    QList<State> states;
    int unknownLine = -1;
};

/**
 * Tries every order of @p lines applying to @p start.
 *  - @c applies(state, line) -> Applicability; @c apply(state, line) -> State.
 *  - @c better(a, b): @p a is at least as good as @p b for the choosing player (false: not comparable).
 *  - @c stateKey(state) -> QString: equal keys mean equal states. @c lineKind(line) -> QString: lines of one kind do
 *    the same thing, so only one of them is tried at each step (four equal doublers stay cheap).
 *  - Only the lines of the lowest @c Line::rankClass among those that apply are offered at each step (CR 616.1).
 */
template <typename State,
          typename Line,
          typename Applies,
          typename Apply,
          typename Better,
          typename StateKey,
          typename LineKind>
OrderResult<State> orderReplacements(const State &start,
                                     const QList<Line> &lines,
                                     Applies applies,
                                     Apply apply,
                                     Better better,
                                     StateKey stateKey,
                                     LineKind lineKind,
                                     int maxStates = MAX_ORDER_STATES)
{
    OrderResult<State> out;
    QList<bool> used(lines.size(), false);
    QSet<QString> visited;
    QList<QString> resultKeys;
    QList<State> results;
    bool tooMany = false;
    int unknownLine = -1;

    std::function<bool(const State &)> visit = [&](const State &state) {
        QStringList usedKinds;
        for (int i = 0; i < lines.size(); ++i) {
            if (used[i]) {
                usedKinds.append(lineKind(lines[i]));
            }
        }
        usedKinds.sort();
        const QString key = stateKey(state) + QLatin1Char('#') + usedKinds.join(QLatin1Char(','));
        if (visited.contains(key)) {
            return true;
        }
        if (visited.size() >= maxStates) {
            tooMany = true;
            return false;
        }
        visited.insert(key);
        QList<int> candidates;
        for (int i = 0; i < lines.size(); ++i) {
            if (used[i]) {
                continue;
            }
            const Applicability a = applies(state, lines[i]);
            if (a == Applicability::Unknown) {
                unknownLine = i;
                return false;
            }
            if (a == Applicability::Yes) {
                candidates.append(i);
            }
        }
        if (candidates.isEmpty()) {
            const QString resultKey = stateKey(state);
            if (!resultKeys.contains(resultKey)) {
                resultKeys.append(resultKey);
                results.append(state);
            }
            return true;
        }
        int lowest = lines[candidates.first()].rankClass;
        for (int i : candidates) {
            lowest = std::min(lowest, int(lines[i].rankClass));
        }
        QSet<QString> tried;
        for (int i : candidates) {
            if (lines[i].rankClass != lowest || tried.contains(lineKind(lines[i]))) {
                continue;
            }
            tried.insert(lineKind(lines[i]));
            used[i] = true;
            const bool ok = visit(apply(state, lines[i]));
            used[i] = false;
            if (!ok) {
                return false;
            }
        }
        return true;
    };

    if (!visit(start)) {
        out.kind = tooMany ? OrderResult<State>::Kind::TooMany : OrderResult<State>::Kind::Unknown;
        out.unknownLine = unknownLine;
        return out;
    }
    for (const State &candidate : results) {
        bool best = true;
        for (const State &other : results) {
            if (!better(candidate, other)) {
                best = false;
                break;
            }
        }
        if (best) {
            out.kind = OrderResult<State>::Kind::Unique;
            out.state = candidate;
            return out;
        }
    }
    out.kind = OrderResult<State>::Kind::Choice;
    out.states = results;
    return out;
}

} // namespace effectsupport

#endif
