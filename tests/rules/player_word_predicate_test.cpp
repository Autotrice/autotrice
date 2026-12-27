/** @file player_word_predicate_test.cpp
 *  @brief review-G1: the player-word questions readers used to answer by hand-matching strings are asked of
 *         rules::PlayerSpec instead: "every opponent" (isOpponentsOnly) and Forge's `A & B` joiner (joinedParts).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/player_spec.h>

using rules::PlayerSpec;

TEST(PlayerWordPredicate, OpponentsOnlyIsThePlainOpponentWords)
{
    for (const char *form : {"Opponent", "Player.Opponent", " Player.Opponent ", "Player.Other"}) {
        EXPECT_TRUE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
    // A property on an opponent base names some opponents, not every one; the other player words are not opponents.
    for (const char *form : {"Opponent.withMoreLandsThanYou", "Opponent.IsCorrupted", "Player", "You", "Opponents",
                             "OppNonTriggeredTarget", "TriggeredCardOpponent", "Player.OppCtrl", ""}) {
        EXPECT_FALSE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
}

TEST(PlayerWordPredicate, JoinedPartsSplitsForgesJoiner)
{
    EXPECT_EQ(PlayerSpec::joinedParts(QStringLiteral("CardController & ReplacedTarget")),
              (QStringList{QStringLiteral("CardController"), QStringLiteral("ReplacedTarget")}));
    EXPECT_EQ(
        PlayerSpec::joinedParts(QStringLiteral(" You & TriggeredTarget & TriggeredPlayer ")),
        (QStringList{QStringLiteral("You"), QStringLiteral("TriggeredTarget"), QStringLiteral("TriggeredPlayer")}));
    // No joiner, or an empty side: not a joined value.
    for (const char *form : {"You", "", "You & ", " & You", "You &  & Player"}) {
        EXPECT_TRUE(PlayerSpec::joinedParts(form).isEmpty()) << form;
    }
}

TEST(PlayerWordPredicate, CombinedKindReadsThroughTheJoiner)
{
    const PlayerSpec both = PlayerSpec::parse(QStringLiteral("You & TriggeredTarget"));
    ASSERT_EQ(both.kind, PlayerSpec::Kind::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, PlayerSpec::Kind::You);
    EXPECT_EQ(both.parts[1].kind, PlayerSpec::Kind::TriggeredTarget);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("You & ")).kind, PlayerSpec::Kind::Unsupported);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Targeted & You")).kind, PlayerSpec::Kind::Unsupported);
}
