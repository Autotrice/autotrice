#include "server_swiss.h"

#include <QHash>
#include <algorithm>

namespace swiss
{

bool Event::addPlayer(const QString &name)
{
    if (name.isEmpty() || names.contains(name) || !rounds.isEmpty()) {
        return false;
    }
    names.append(name);
    return true;
}

void Event::drop(const QString &name)
{
    if (names.contains(name)) {
        droppedNames.insert(name);
    }
}

int Event::resultIndex(int round, const QString &player) const
{
    for (int i = 0; i < results.size(); ++i) {
        if (resultRound.at(i) == round && (results.at(i).first == player || results.at(i).second == player)) {
            return i;
        }
    }
    return -1;
}

bool Event::roundOpen() const
{
    if (rounds.isEmpty()) {
        return false;
    }
    for (const Pairing &p : rounds.last()) {
        if (resultIndex(rounds.size(), p.first) < 0) {
            return true;
        }
    }
    return false;
}

bool Event::havePlayed(const QString &a, const QString &b) const
{
    for (const MatchResult &r : results) {
        if ((r.first == a && r.second == b) || (r.first == b && r.second == a)) {
            return true;
        }
    }
    for (const QList<Pairing> &round : rounds) {
        for (const Pairing &p : round) {
            if ((p.first == a && p.second == b) || (p.first == b && p.second == a)) {
                return true;
            }
        }
    }
    return false;
}

bool Event::hasResult(int round, const QString &player) const
{
    return resultIndex(round, player) >= 0;
}

namespace
{

/** Pairs @p order front to back, each with the first later player it may meet; backtracks when one is left alone. */
bool pairUp(QStringList &order, QList<Pairing> &out, const std::function<bool(const QString &, const QString &)> &may)
{
    if (order.isEmpty()) {
        return true;
    }
    const QString first = order.takeFirst();
    for (int i = 0; i < order.size(); ++i) {
        const QString second = order.at(i);
        if (!may(first, second)) {
            continue;
        }
        order.removeAt(i);
        out.append({first, second});
        if (pairUp(order, out, may)) {
            return true;
        }
        out.removeLast();
        order.insert(i, second);
    }
    order.prepend(first);
    return false;
}

void shuffle(QStringList &list, const RandBelow &randBelow)
{
    for (int i = list.size() - 1; i > 0; --i) {
        list.swapItemsAt(i, randBelow(i + 1));
    }
}

} // namespace

QList<Pairing> Event::pairNextRound(const RandBelow &randBelow)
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
    if (active.size() < 2) {
        return {};
    }

    // Random order first, then (after round 1) a stable sort by match points keeps ties in random order.
    shuffle(active, randBelow);
    if (!rounds.isEmpty()) {
        QHash<QString, int> points;
        for (const Standing &s : standings()) {
            points.insert(s.name, s.matchPoints);
        }
        std::stable_sort(active.begin(), active.end(),
                         [&points](const QString &a, const QString &b) { return points.value(a) > points.value(b); });
    }

    QList<Pairing> round;
    if (active.size() % 2 == 1) {
        // The lowest-ranked player who hasn't had a bye; everyone has had one only in a tiny event.
        int byeAt = active.size() - 1;
        for (int i = active.size() - 1; i >= 0; --i) {
            if (!havePlayed(active.at(i), QString())) {
                byeAt = i;
                break;
            }
        }
        round.append({active.takeAt(byeAt), QString()});
    }

    QList<Pairing> tables;
    QStringList order = active;
    if (!pairUp(order, tables, [this](const QString &a, const QString &b) { return !havePlayed(a, b); })) {
        // No rematch-free pairing exists (a small event late on): pair by standing alone.
        tables.clear();
        order = active;
        pairUp(order, tables, [](const QString &, const QString &) { return true; });
    }
    round = tables + round; // byes listed last
    rounds.append(round);
    for (const Pairing &p : round) {
        if (p.isBye()) {
            results.append({p.first, QString(), 2, 0, 0});
            resultRound.append(rounds.size());
        }
    }
    return round;
}

bool Event::report(const MatchResult &result)
{
    if (rounds.isEmpty()) {
        return false;
    }
    const int round = rounds.size();
    for (const Pairing &p : rounds.last()) {
        if (p.isBye()) {
            continue;
        }
        const bool same = p.first == result.first && p.second == result.second;
        const bool swapped = p.first == result.second && p.second == result.first;
        if (!same && !swapped) {
            continue;
        }
        if (resultIndex(round, p.first) >= 0) {
            return false;
        }
        MatchResult stored = result;
        if (swapped) {
            stored = result.swapped();
        }
        results.append(stored);
        resultRound.append(round);
        return true;
    }
    return false;
}

bool Event::correct(const MatchResult &result)
{
    if (rounds.isEmpty()) {
        return false;
    }
    const int index = resultIndex(rounds.size(), result.first);
    if (index < 0 || results.at(index).second.isEmpty()) {
        return false;
    }
    const MatchResult &old = results.at(index);
    if (old.first == result.first && old.second == result.second) {
        results[index] = result;
        return true;
    }
    if (old.first == result.second && old.second == result.first) {
        results[index] = result.swapped();
        return true;
    }
    return false;
}

QList<Standing> Event::standings() const
{
    QHash<QString, Standing> by;
    QHash<QString, QStringList> opponents;
    for (const QString &name : names) {
        Standing s;
        s.name = name;
        s.dropped = droppedNames.contains(name);
        by.insert(name, s);
    }
    const auto addSide = [&by](const QString &who, int won, int lost, int drawn, bool agreedDraw) {
        Standing &s = by[who];
        s.matchesPlayed += 1;
        s.matchPoints += agreedDraw ? kDrawPoints : won > lost ? kWinPoints : won == lost ? kDrawPoints : 0;
        s.gamesPlayed += won + lost + drawn;
        s.gamePoints += won * kWinPoints + drawn * kDrawPoints;
    };
    for (const MatchResult &r : results) {
        addSide(r.first, r.firstWins, r.secondWins, r.draws, r.agreedDraw);
        if (!r.second.isEmpty()) {
            addSide(r.second, r.secondWins, r.firstWins, r.draws, r.agreedDraw);
            opponents[r.first].append(r.second);
            opponents[r.second].append(r.first);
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
