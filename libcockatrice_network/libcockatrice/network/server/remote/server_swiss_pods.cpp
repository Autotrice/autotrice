#include "server_swiss_pods.h"

#include <QHash>
#include <algorithm>

namespace swiss
{

namespace
{
/** Whether two player lists hold the same names, whatever their order. */
bool samePlayers(QStringList a, QStringList b)
{
    if (a.size() != b.size()) {
        return false;
    }
    a.sort();
    b.sort();
    return a == b;
}
} // namespace

bool PodEvent::addPlayer(const QString &name)
{
    if (name.isEmpty() || names.contains(name) || !rounds.isEmpty()) {
        return false;
    }
    names.append(name);
    return true;
}

void PodEvent::drop(const QString &name)
{
    if (names.contains(name)) {
        droppedNames.insert(name);
    }
}

int PodEvent::resultIndex(int round, const QString &player) const
{
    for (int i = 0; i < results.size(); ++i) {
        if (resultRound.at(i) == round && results.at(i).players.contains(player)) {
            return i;
        }
    }
    return -1;
}

bool PodEvent::roundOpen() const
{
    if (rounds.isEmpty()) {
        return false;
    }
    for (const Pod &pod : rounds.last()) {
        if (resultIndex(rounds.size(), pod.players.first()) < 0) {
            return true;
        }
    }
    return false;
}

bool PodEvent::havePlayed(const QString &a, const QString &b) const
{
    for (const PodResult &r : results) {
        if (r.players.contains(a) && r.players.contains(b)) {
            return true;
        }
    }
    for (const QList<Pod> &round : rounds) {
        for (const Pod &pod : round) {
            if (pod.players.contains(a) && pod.players.contains(b)) {
                return true;
            }
        }
    }
    return false;
}

bool PodEvent::hasResult(int round, const QString &player) const
{
    return resultIndex(round, player) >= 0;
}

QList<int> PodEvent::podSizes(int count, int maxPodSize)
{
    QList<int> sizes;
    if (count <= 0) {
        return sizes;
    }
    if (count == 1) {
        sizes.append(count);
        return sizes;
    }
    if (maxPodSize <= 2) {
        for (int left = count; left > 0; left -= 2) {
            sizes.append(qMin(left, 2));
        }
        return sizes;
    }
    const int pods = (count + maxPodSize - 1) / maxPodSize;
    const int base = count / pods;
    const int extra = count % pods;
    for (int i = 0; i < pods; ++i) {
        sizes.append(base + (i < extra ? 1 : 0));
    }
    return sizes;
}

QList<Pod> PodEvent::arrange(const QStringList &ordered,
                             const QList<int> &sizes,
                             const std::function<bool(const QString &, const QString &)> &may)
{
    QStringList remaining = ordered;
    QList<Pod> pods;
    // Bounded backtracking: a large pod count could otherwise explore forever when rematches are unavoidable.
    int budget = 20000;
    std::function<bool(int)> fillPods = [&](int podIndex) -> bool {
        if (podIndex == sizes.size()) {
            return true;
        }
        Pod pod;
        std::function<bool()> fillPod = [&]() -> bool {
            if (--budget < 0) {
                return false;
            }
            if (pod.players.size() == sizes.at(podIndex)) {
                pods.append(pod);
                if (fillPods(podIndex + 1)) {
                    return true;
                }
                pods.removeLast();
                return false;
            }
            for (int i = 0; i < remaining.size(); ++i) {
                const QString candidate = remaining.at(i);
                const bool fits = std::all_of(pod.players.begin(), pod.players.end(),
                                              [&](const QString &other) { return may(candidate, other); });
                if (!fits) {
                    continue;
                }
                remaining.removeAt(i);
                pod.players.append(candidate);
                if (fillPod()) {
                    return true;
                }
                pod.players.removeLast();
                remaining.insert(i, candidate);
            }
            return false;
        };
        return fillPod();
    };
    if (!fillPods(0)) {
        return {};
    }
    return pods;
}

QList<Pod> PodEvent::pairNextRound(const RandBelow &randBelow)
{
    if (roundOpen() || rounds.size() >= maxRounds) {
        return {};
    }
    QStringList active;
    for (const QString &name : names) {
        if (!droppedNames.contains(name)) {
            active.append(name);
        }
    }
    if (active.isEmpty()) {
        return {};
    }

    // Random order first, then (after round 1) a stable sort by match points keeps ties in random order.
    for (int i = active.size() - 1; i > 0; --i) {
        active.swapItemsAt(i, randBelow(i + 1));
    }
    if (!rounds.isEmpty()) {
        QHash<QString, int> points;
        for (const Standing &s : standings()) {
            points.insert(s.name, s.matchPoints);
        }
        std::stable_sort(active.begin(), active.end(),
                         [&points](const QString &a, const QString &b) { return points.value(a) > points.value(b); });
    }

    const QList<int> sizes = podSizes(active.size(), maxPodSize);
    QList<Pod> round = arrange(active, sizes, [this](const QString &a, const QString &b) { return !havePlayed(a, b); });
    if (round.isEmpty()) {
        // No rematch-free arrangement exists (a small event late on): fill by standing alone.
        round = arrange(active, sizes, [](const QString &, const QString &) { return true; });
    }

    rounds.append(round);
    for (const Pod &pod : round) {
        if (pod.isBye()) {
            results.append({pod.players, pod.players, false});
            resultRound.append(rounds.size());
        }
    }
    return round;
}

bool PodEvent::report(const PodResult &result)
{
    if (rounds.isEmpty() || result.winners.size() > 1 || (result.agreedDraw && !result.winners.isEmpty())) {
        return false;
    }
    const int round = rounds.size();
    for (const Pod &pod : rounds.last()) {
        if (!samePlayers(pod.players, result.players)) {
            continue;
        }
        if (resultIndex(round, pod.players.first()) >= 0) {
            return false;
        }
        for (const QString &winner : result.winners) {
            if (!pod.players.contains(winner)) {
                return false;
            }
        }
        PodResult stored = result;
        stored.players = pod.players;
        results.append(stored);
        resultRound.append(round);
        return true;
    }
    return false;
}

bool PodEvent::correct(const PodResult &result)
{
    if (rounds.isEmpty() || result.winners.size() > 1 || (result.agreedDraw && !result.winners.isEmpty())) {
        return false;
    }
    const int round = rounds.size();
    for (int i = 0; i < results.size(); ++i) {
        if (resultRound.at(i) == round && samePlayers(results.at(i).players, result.players)) {
            for (const QString &winner : result.winners) {
                if (!results.at(i).players.contains(winner)) {
                    return false;
                }
            }
            results[i].winners = result.winners;
            results[i].agreedDraw = result.agreedDraw;
            return true;
        }
    }
    return false;
}

QList<Standing> PodEvent::standings() const
{
    QHash<QString, Standing> by;
    QHash<QString, QStringList> opponents;
    for (const QString &name : names) {
        Standing s;
        s.name = name;
        s.dropped = droppedNames.contains(name);
        by.insert(name, s);
    }
    for (const PodResult &r : results) {
        const bool draw = r.isDraw();
        for (const QString &who : r.players) {
            Standing &s = by[who];
            s.matchesPlayed += 1;
            s.matchPoints += draw ? kDrawPoints : (r.winners.contains(who) ? kWinPoints : 0);
            s.gamesPlayed += 1;
            s.gamePoints += draw ? kDrawPoints : (r.winners.contains(who) ? kWinPoints : 0);
            for (const QString &other : r.players) {
                if (other != who) {
                    opponents[who].append(other);
                }
            }
        }
    }
    for (Standing &s : by) {
        s.matchWinPercent =
            s.matchesPlayed ? qMax(kPercentFloor, double(s.matchPoints) / (kWinPoints * s.matchesPlayed)) : 0;
        s.gameWinPercent = s.gamesPlayed ? qMax(kPercentFloor, double(s.gamePoints) / (kWinPoints * s.gamesPlayed)) : 0;
    }
    for (Standing &s : by) {
        const QStringList &faced = opponents.value(s.name);
        double omw = 0;
        double ogw = 0;
        for (const QString &o : faced) {
            omw += by.value(o).matchWinPercent;
            ogw += by.value(o).gameWinPercent;
        }
        s.opponentMatchWinPercent = faced.isEmpty() ? 0 : omw / faced.size();
        s.opponentGameWinPercent = faced.isEmpty() ? 0 : ogw / faced.size();
    }
    QList<Standing> out = by.values();
    std::sort(out.begin(), out.end(), [](const Standing &a, const Standing &b) {
        if (a.matchPoints != b.matchPoints) {
            return a.matchPoints > b.matchPoints;
        }
        if (!qFuzzyCompare(1 + a.opponentMatchWinPercent, 1 + b.opponentMatchWinPercent)) {
            return a.opponentMatchWinPercent > b.opponentMatchWinPercent;
        }
        if (!qFuzzyCompare(1 + a.gameWinPercent, 1 + b.gameWinPercent)) {
            return a.gameWinPercent > b.gameWinPercent;
        }
        if (!qFuzzyCompare(1 + a.opponentGameWinPercent, 1 + b.opponentGameWinPercent)) {
            return a.opponentGameWinPercent > b.opponentGameWinPercent;
        }
        return a.name < b.name;
    });
    return out;
}

} // namespace swiss
