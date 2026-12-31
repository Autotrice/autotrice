/** @file random_pick_test.cpp
 *  @brief randompick::index / takeOne / partialShuffle / shuffle: the draws they make on the server RNG, in order
 *         (a replay depends on the exact call sequence), and that a shuffle keeps every element.
 *  @ingroup Tests
 */

#include <QList>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <utility>
#include <vector>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// Records every (min, max) asked and answers with the top of the range.
class RecordingRng : public RNG_Abstract
{
public:
    std::vector<std::pair<int, int>> calls;
    unsigned int rand(int min, int max) override
    {
        calls.emplace_back(min, max);
        return static_cast<unsigned int>(max);
    }
};

class RandomPickTest : public ::testing::Test
{
protected:
    RecordingRng recording;
    void SetUp() override
    {
        rng = &recording;
    }
    void TearDown() override
    {
        rng = nullptr;
    }
};

TEST_F(RandomPickTest, IndexDrawsOnceOverTheWholeList)
{
    EXPECT_EQ(randompick::index(5), 4);
    ASSERT_EQ(recording.calls.size(), 1u);
    EXPECT_EQ(recording.calls[0], std::make_pair(0, 4));
}

TEST_F(RandomPickTest, TakeOneRemovesTheDrawnElement)
{
    QList<int> items{10, 20, 30};
    EXPECT_EQ(randompick::takeOne(items), 30);
    EXPECT_EQ(items, (QList<int>{10, 20}));
    ASSERT_EQ(recording.calls.size(), 1u);
    EXPECT_EQ(recording.calls[0], std::make_pair(0, 2));
}

TEST_F(RandomPickTest, ShuffleDrawsSizeMinusOneTimesFromEachPositionToTheEnd)
{
    QList<int> items{1, 2, 3, 4};
    randompick::shuffle(items);
    const std::vector<std::pair<int, int>> expected{{0, 3}, {1, 3}, {2, 3}};
    EXPECT_EQ(recording.calls, expected);
    EXPECT_EQ(items, (QList<int>{4, 1, 2, 3}));
}

TEST_F(RandomPickTest, PartialShuffleStopsAfterCountDrawsAndKeepsEveryElement)
{
    QList<int> items{1, 2, 3, 4, 5};
    randompick::partialShuffle(items, 2);
    const std::vector<std::pair<int, int>> expected{{0, 4}, {1, 4}};
    EXPECT_EQ(recording.calls, expected);
    EXPECT_EQ(items.mid(0, 2), (QList<int>{5, 1}));
    QList<int> sorted = items;
    std::sort(sorted.begin(), sorted.end());
    EXPECT_EQ(sorted, (QList<int>{1, 2, 3, 4, 5}));
}

TEST_F(RandomPickTest, EmptyAndSingleListsDrawNothing)
{
    QList<int> none;
    QList<int> one{7};
    randompick::shuffle(none);
    randompick::shuffle(one);
    EXPECT_TRUE(recording.calls.empty());
    EXPECT_EQ(one, (QList<int>{7}));
}

} // namespace
