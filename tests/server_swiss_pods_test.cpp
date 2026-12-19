/** @file server_swiss_pods_test.cpp
 *  @brief Swiss pairing and standings for multiplayer pod events.
 *  @ingroup Tests
 */

#include "server_swiss_pods.h"

#include <QSet>
#include <gtest/gtest.h>

namespace
{

/** A deterministic RNG: a small LCG so pairings are reproducible per seed. */
swiss::RandBelow lcg(unsigned seed)
{
    return [state = seed](int bound) mutable {
        state = state * 1103515245u + 12345u;
        return static_cast<int>((state >> 8) % static_cast<unsigned>(bound));
    };
}

swiss::PodEvent eventOf(int players, int rounds = 3)
{
    swiss::PodEvent event(rounds);
    for (int i = 0; i < players; ++i) {
        event.addPlayer(QStringLiteral("P%1").arg(i + 1));
    }
    return event;
}

/** Reports every open pod: the first-listed player wins. */
void finishRound(swiss::PodEvent &event)
{
    for (const swiss::Pod &pod : event.pairings(event.roundNumber())) {
        if (!pod.isBye()) {
            ASSERT_TRUE(event.report({pod.players, {pod.players.first()}, false}));
        }
    }
}

int pointsOf(const QList<swiss::Standing> &table, const QString &name)
{
    for (const swiss::Standing &s : table) {
        if (s.name == name) {
            return s.matchPoints;
        }
    }
    return -1;
}

TEST(SwissPodsTest, PodSizesStayEvenAndNeverLeaveATableOfOne)
{
    EXPECT_EQ(swiss::PodEvent::podSizes(8, 4), (QList<int>{4, 4}));
    EXPECT_EQ(swiss::PodEvent::podSizes(5, 4), (QList<int>{3, 2}));
    EXPECT_EQ(swiss::PodEvent::podSizes(6, 4), (QList<int>{3, 3}));
    EXPECT_EQ(swiss::PodEvent::podSizes(9, 4), (QList<int>{3, 3, 3}));
    EXPECT_EQ(swiss::PodEvent::podSizes(10, 4), (QList<int>{4, 3, 3}));
    EXPECT_EQ(swiss::PodEvent::podSizes(3, 4), (QList<int>{3}));
    EXPECT_EQ(swiss::PodEvent::podSizes(1, 4), (QList<int>{1}));
    EXPECT_EQ(swiss::PodEvent::podSizes(5, 2), (QList<int>{2, 2, 1}));
}

TEST(SwissPodsTest, EightPlayersMakeTwoPodsOfFourAndNoRoundOpensEarly)
{
    auto event = eventOf(8);
    const auto round1 = event.pairNextRound(lcg(1));
    ASSERT_EQ(round1.size(), 2);
    QSet<QString> seen;
    for (const auto &pod : round1) {
        EXPECT_EQ(pod.players.size(), 4);
        for (const QString &name : pod.players) {
            seen << name;
        }
    }
    EXPECT_EQ(seen.size(), 8);
    EXPECT_TRUE(event.roundOpen());
    EXPECT_TRUE(event.pairNextRound(lcg(2)).isEmpty()); // results first
}

TEST(SwissPodsTest, FivePlayersMakeAPodOfThreeAndAPodOfTwo)
{
    auto event = eventOf(5);
    const auto round1 = event.pairNextRound(lcg(3));
    ASSERT_EQ(round1.size(), 2);
    EXPECT_EQ(round1.at(0).players.size(), 3);
    EXPECT_EQ(round1.at(1).players.size(), 2);
    QSet<QString> seen;
    for (const auto &pod : round1) {
        for (const QString &name : pod.players) {
            seen << name;
        }
    }
    EXPECT_EQ(seen.size(), 5);
}

TEST(SwissPodsTest, WinnersScoreThreeAndEveryoneElseNothing)
{
    auto event = eventOf(8);
    const auto round1 = event.pairNextRound(lcg(4));
    ASSERT_EQ(round1.size(), 2);
    ASSERT_TRUE(event.report({round1.at(0).players, {round1.at(0).players.at(2)}, false}));
    ASSERT_TRUE(event.report({round1.at(1).players, {round1.at(1).players.at(1)}, false}));
    EXPECT_FALSE(event.roundOpen());
    const auto table = event.standings();
    EXPECT_EQ(pointsOf(table, round1.at(0).players.at(2)), 3);
    EXPECT_EQ(pointsOf(table, round1.at(0).players.at(0)), 0);
    EXPECT_EQ(pointsOf(table, round1.at(1).players.at(1)), 3);
    EXPECT_EQ(table.first().matchPoints, 3);
}

TEST(SwissPodsTest, ADrawGivesEveryPlayerOnePoint)
{
    auto event = eventOf(8);
    const auto round1 = event.pairNextRound(lcg(5));
    for (const auto &pod : round1) {
        ASSERT_TRUE(event.report({pod.players, {}, true}));
    }
    const auto table = event.standings();
    for (const auto &s : table) {
        EXPECT_EQ(s.matchPoints, 1);
    }
}

TEST(SwissPodsTest, RoundTwoPutsTheRoundOneWinnersTogetherFirst)
{
    auto event = eventOf(12);
    const auto round1 = event.pairNextRound(lcg(6));
    QStringList winners;
    for (const auto &pod : round1) {
        winners << pod.players.first();
        ASSERT_TRUE(event.report({pod.players, {pod.players.first()}, false}));
    }
    const auto round2 = event.pairNextRound(lcg(7));
    ASSERT_EQ(round2.size(), 3);
    // The top pod is filled from the highest-ranked players down: all the winners.
    const swiss::Pod &top = round2.first();
    for (const QString &winner : winners) {
        EXPECT_TRUE(top.players.contains(winner)) << winner.toStdString();
    }
    QSet<QString> seen;
    for (const auto &pod : round2) {
        for (const QString &name : pod.players) {
            seen << name;
        }
    }
    EXPECT_EQ(seen.size(), 12);
}

TEST(SwissPodsTest, ThreeRoundsFinishTheEventAndKeepEveryResult)
{
    auto event = eventOf(10);
    for (int round = 1; round <= 3; ++round) {
        ASSERT_EQ(event.pairNextRound(lcg(round * 11)).size(), 3) << "round " << round;
        finishRound(event);
    }
    EXPECT_TRUE(event.finished());
    EXPECT_TRUE(event.pairNextRound(lcg(99)).isEmpty());
    const auto table = event.standings();
    ASSERT_EQ(table.size(), 10);
    for (const auto &s : table) {
        EXPECT_EQ(s.matchesPlayed, 3);
    }
    for (int i = 1; i < table.size(); ++i) {
        EXPECT_GE(table.at(i - 1).matchPoints, table.at(i).matchPoints);
    }
}

TEST(SwissPodsTest, TheHostCorrectsAWinner)
{
    auto event = eventOf(4);
    const auto round1 = event.pairNextRound(lcg(8));
    ASSERT_EQ(round1.size(), 1);
    const QStringList pod = round1.first().players;
    ASSERT_TRUE(event.report({pod, {pod.at(0)}, false}));
    ASSERT_FALSE(event.report({pod, {pod.at(1)}, false})); // already reported
    ASSERT_TRUE(event.correct({pod, {pod.at(1)}, false}));
    EXPECT_EQ(pointsOf(event.standings(), pod.at(1)), 3);
    EXPECT_EQ(pointsOf(event.standings(), pod.at(0)), 0);
}

TEST(SwissPodsTest, ArrangeBacktracksOutOfARematchDeadEnd)
{
    // Greedy fills the first pod with A + C (its first allowed partner) and then strands B with D.
    const QStringList order{"A", "C", "B", "D"};
    const QSet<QString> allowed{"A|B", "A|C", "C|D"};
    const auto may = [&allowed](const QString &a, const QString &b) {
        const QString key = a < b ? a + QLatin1Char('|') + b : b + QLatin1Char('|') + a;
        return allowed.contains(key);
    };
    const QList<swiss::Pod> pods = swiss::PodEvent::arrange(order, {2, 2}, may);
    ASSERT_EQ(pods.size(), 2);
    for (const auto &pod : pods) {
        EXPECT_TRUE(may(pod.players.at(0), pod.players.at(1))) << pod.players.join(',').toStdString();
    }
}

TEST(SwissPodsTest, ArrangeIsEmptyWhenNoArrangementFits)
{
    EXPECT_TRUE(swiss::PodEvent::arrange({"A", "B"}, {2}, [](const QString &, const QString &) { return false; }).isEmpty());
}

TEST(SwissPodsTest, ADroppedPlayerKeepsTheirRecordAndIsNotPaired)
{
    auto event = eventOf(8);
    event.pairNextRound(lcg(10));
    finishRound(event);
    event.drop("P1");
    for (const auto &pod : event.pairNextRound(lcg(11))) {
        EXPECT_FALSE(pod.players.contains("P1"));
    }
    bool found = false;
    for (const auto &s : event.standings()) {
        if (s.name == "P1") {
            found = true;
            EXPECT_TRUE(s.dropped);
            EXPECT_EQ(s.matchesPlayed, 1);
        }
    }
    EXPECT_TRUE(found);
}

TEST(SwissPodsTest, ASinglePlayerGetsABye)
{
    auto event = eventOf(1);
    const auto round1 = event.pairNextRound(lcg(9));
    ASSERT_EQ(round1.size(), 1);
    EXPECT_TRUE(round1.first().isBye());
    EXPECT_FALSE(event.roundOpen()); // the bye is recorded at once
    EXPECT_EQ(pointsOf(event.standings(), QStringLiteral("P1")), 3);
}

} // namespace
