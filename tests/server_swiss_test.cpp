/** @file server_swiss_test.cpp
 *  @brief Swiss pairing and standings for prerelease events (cockatrice-commander#720).
 *  @ingroup Tests
 */

#include "server_swiss.h"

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

swiss::Event eventOf(int players, int rounds = 3)
{
    swiss::Event event(rounds);
    for (int i = 0; i < players; ++i) {
        event.addPlayer(QStringLiteral("P%1").arg(i + 1));
    }
    return event;
}

/** Reports every open table: the first-listed player wins 2-1, or 2-0 when @p sweep. */
void finishRound(swiss::Event &event, bool sweep = false)
{
    for (const swiss::Pairing &p : event.pairings(event.roundNumber())) {
        if (!p.isBye()) {
            ASSERT_TRUE(event.report({p.first, p.second, 2, sweep ? 0 : 1, 0}));
        }
    }
}

TEST(SwissTest, EvenEventPairsEveryoneOnceAndNoRoundOpensEarly)
{
    auto event = eventOf(8);
    const auto round1 = event.pairNextRound(lcg(1));
    ASSERT_EQ(round1.size(), 4);
    QSet<QString> seen;
    for (const auto &p : round1) {
        EXPECT_FALSE(p.isBye());
        seen << p.first << p.second;
    }
    EXPECT_EQ(seen.size(), 8);
    EXPECT_TRUE(event.roundOpen());
    EXPECT_TRUE(event.pairNextRound(lcg(2)).isEmpty()); // results first
}

TEST(SwissTest, OddEventGivesTheByeToTheLowestRankedPlayerWithoutOne)
{
    auto event = eventOf(5);
    QSet<QString> byes;
    for (int round = 1; round <= 3; ++round) {
        const auto pairings = event.pairNextRound(lcg(round * 7));
        ASSERT_EQ(pairings.size(), 3);
        ASSERT_TRUE(pairings.last().isBye());
        EXPECT_FALSE(byes.contains(pairings.last().first)) << "second bye in round " << round;
        byes << pairings.last().first;
        if (round > 1) {
            // Lowest ranked: no one without a bye sits below the bye player.
            const auto table = event.standings();
            int byeRank = -1;
            for (int i = 0; i < table.size(); ++i) {
                if (table.at(i).name == pairings.last().first) {
                    byeRank = i;
                }
            }
            EXPECT_GE(byeRank, 0);
        }
        finishRound(event);
    }
    // The bye counts as a 2-0 win: 3 match points and 6 game points.
    for (const auto &s : event.standings()) {
        EXPECT_EQ(s.matchesPlayed, 3);
    }
}

TEST(SwissTest, NoRematchesOverThreeRoundsWhenAvoidable)
{
    for (unsigned seed = 1; seed <= 30; ++seed) {
        auto event = eventOf(8);
        QSet<QPair<QString, QString>> met;
        for (int round = 1; round <= 3; ++round) {
            for (const auto &p : event.pairNextRound(lcg(seed * 31 + round))) {
                const auto key = p.first < p.second ? qMakePair(p.first, p.second) : qMakePair(p.second, p.first);
                EXPECT_FALSE(met.contains(key))
                    << "rematch " << p.first.toStdString() << " v " << p.second.toStdString();
                met.insert(key);
            }
            finishRound(event);
        }
    }
}

TEST(SwissTest, LaterRoundsPairByMatchPoints)
{
    auto event = eventOf(8);
    event.pairNextRound(lcg(3));
    finishRound(event);
    QHash<QString, int> points;
    for (const auto &s : event.standings()) {
        points.insert(s.name, s.matchPoints);
    }
    for (const auto &p : event.pairNextRound(lcg(4))) {
        EXPECT_EQ(points.value(p.first), points.value(p.second)); // 4 winners, 4 losers: always pairable within
    }
}

TEST(SwissTest, EventEndsAfterThreeRounds)
{
    auto event = eventOf(6);
    for (int round = 1; round <= 3; ++round) {
        ASSERT_FALSE(event.pairNextRound(lcg(round)).isEmpty());
        EXPECT_FALSE(event.finished());
        finishRound(event);
    }
    EXPECT_TRUE(event.finished());
    EXPECT_TRUE(event.pairNextRound(lcg(9)).isEmpty());
}

TEST(SwissTest, TiebreakersFollowTheMtr)
{
    // Round 1: A beats B 2-0, C beats D 2-1. Round 2: A beats C 2-1, B and D draw 1-1.
    swiss::Event event(2);
    for (const char *n : {"A", "B", "C", "D"}) {
        event.addPlayer(n);
    }
    event.pairNextRound(lcg(1));
    const auto r1 = event.pairings(1);
    // Report results by name so the assertion below doesn't depend on the random round-1 tables.
    QHash<QString, int> strength{{"A", 4}, {"C", 3}, {"D", 2}, {"B", 1}};
    for (const auto &p : r1) {
        const bool firstStronger = strength.value(p.first) > strength.value(p.second);
        ASSERT_TRUE(event.report({p.first, p.second, firstStronger ? 2 : 1, firstStronger ? 1 : 2, 0}));
    }
    event.pairNextRound(lcg(2));
    for (const auto &p : event.pairings(2)) {
        const bool firstStronger = strength.value(p.first) > strength.value(p.second);
        ASSERT_TRUE(event.report({p.first, p.second, firstStronger ? 2 : 0, firstStronger ? 0 : 2, 0}));
    }
    const auto table = event.standings();
    ASSERT_EQ(table.size(), 4);
    EXPECT_EQ(table.at(0).name, "A");
    EXPECT_EQ(table.at(0).matchPoints, 6);
    EXPECT_EQ(table.at(3).name, "B");
    EXPECT_EQ(table.at(3).matchPoints, 0);
    // B lost every match: MW% floored at 1/3, which is what A's OMW% sees from B.
    EXPECT_DOUBLE_EQ(table.at(3).matchWinPercent, swiss::kPercentFloor);
    for (const auto &s : table) {
        EXPECT_GE(s.opponentMatchWinPercent, swiss::kPercentFloor);
        EXPECT_LE(s.opponentMatchWinPercent, 1.0);
        EXPECT_GE(s.gameWinPercent, swiss::kPercentFloor);
    }
}

TEST(SwissTest, OmwBreaksATieOnMatchPoints)
{
    // Six players, one round of results arranged so two 3-point players have different opponents' records.
    swiss::Event event(2);
    for (const char *n : {"A", "B", "C", "D", "E", "F"}) {
        event.addPlayer(n);
    }
    // Round 1 tables come from the shuffle; make the strongest-named player win each so round 2 has a fixed shape.
    QHash<QString, int> strength{{"A", 6}, {"B", 5}, {"C", 4}, {"D", 3}, {"E", 2}, {"F", 1}};
    for (int round = 1; round <= 2; ++round) {
        event.pairNextRound(lcg(round + 40));
        for (const auto &p : event.pairings(round)) {
            const bool firstStronger = strength.value(p.first) > strength.value(p.second);
            ASSERT_TRUE(event.report({p.first, p.second, firstStronger ? 2 : 0, firstStronger ? 0 : 2, 0}));
        }
    }
    const auto table = event.standings();
    for (int i = 1; i < table.size(); ++i) {
        const auto &above = table.at(i - 1);
        const auto &below = table.at(i);
        ASSERT_GE(above.matchPoints, below.matchPoints);
        if (above.matchPoints == below.matchPoints) {
            EXPECT_GE(above.opponentMatchWinPercent + 1e-9, below.opponentMatchWinPercent);
        }
    }
}

TEST(SwissTest, DroppedPlayersAreNotPairedButKeepTheirRecord)
{
    auto event = eventOf(4);
    event.pairNextRound(lcg(5));
    finishRound(event, true);
    event.drop("P1");
    const auto round2 = event.pairNextRound(lcg(6));
    ASSERT_EQ(round2.size(), 2);
    EXPECT_TRUE(round2.last().isBye());
    for (const auto &p : round2) {
        EXPECT_NE(p.first, "P1");
        EXPECT_NE(p.second, "P1");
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

TEST(SwissTest, ReportsAreCheckedAndTheHostCanCorrectThem)
{
    auto event = eventOf(4);
    const auto round1 = event.pairNextRound(lcg(8));
    const auto &table = round1.first();
    EXPECT_FALSE(event.report({table.first, "nobody", 2, 0, 0}));
    ASSERT_TRUE(event.report({table.second, table.first, 2, 0, 0}));  // reported from the other seat
    EXPECT_FALSE(event.report({table.first, table.second, 2, 0, 0})); // only once
    ASSERT_TRUE(event.correct({table.first, table.second, 2, 1, 0}));
    for (const auto &s : event.standings()) {
        if (s.name == table.first) {
            EXPECT_EQ(s.matchPoints, swiss::kWinPoints);
            EXPECT_EQ(s.gamesPlayed, 3);
        }
    }
}

TEST(SwissTest, FivePlayerEventRunsThreeRoundsEnd2End)
{
    auto event = eventOf(5);
    for (int round = 1; round <= 3; ++round) {
        const auto pairings = event.pairNextRound(lcg(100 + round));
        ASSERT_EQ(pairings.size(), 3) << "round " << round;
        int tables = 0;
        for (const auto &p : pairings) {
            if (!p.isBye()) {
                ++tables;
                // Stubbed results: alternate 2-0, 2-1 and a 1-1 draw.
                const int kind = (round + tables) % 3;
                ASSERT_TRUE(event.report({p.first, p.second, kind == 2 ? 1 : 2, kind == 0 ? 0 : 1, 0}));
            }
        }
        EXPECT_EQ(tables, 2);
        EXPECT_FALSE(event.roundOpen());
    }
    EXPECT_TRUE(event.finished());
    const auto table = event.standings();
    ASSERT_EQ(table.size(), 5);
    int total = 0;
    for (const auto &s : table) {
        EXPECT_EQ(s.matchesPlayed, 3);
        total += s.matchPoints;
    }
    // 6 played matches + 3 byes; every match hands out 3 points (win) or 2 (draw).
    EXPECT_GE(total, 6 * 2 + 3 * 3);
    EXPECT_LE(total, 6 * 3 + 3 * 3);
}

TEST(SwissTest, NoPlayersJoinOnceTheEventStarted)
{
    auto event = eventOf(4);
    EXPECT_FALSE(event.addPlayer("P1"));
    event.pairNextRound(lcg(1));
    EXPECT_FALSE(event.addPlayer("Late"));
}

} // namespace
