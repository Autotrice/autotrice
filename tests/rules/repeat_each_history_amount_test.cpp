/** @file repeat_each_history_amount_test.cpp
 *  @brief REPEAT-HISTORY: a RepeatEach over players may read the iteration player's turn history in a LoseLife
 *         LifeAmount$, and a Token TokenAmount$ may count the iteration player's cards.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &sub, const QString &x, const QString &players = "Player.Opponent")
{
    QMap<QString, QString> svars{{"DBA", sub}, {"X", x}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ " + players + " | RepeatSubAbility$ DBA"), svars);
}

} // namespace

TEST(RepeatEachHistoryAmount, LifeLostThisTurnBecomesTheTargetedPlayersHistory)
{
    const auto plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$LifeLostThisTurn");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "TargetedPlayer$LifeLostThisTurn");
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachHistoryAmount, TokenAmountCountsTheIterationPlayersCards)
{
    const auto plan = planFor("DB$ Token | TokenAmount$ X | TokenScript$ tombspawn | TokenOwner$ Player.IsRemembered",
                              "Count$ValidGraveyard Creature.RememberedPlayerCtrl", "Player");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
    const auto chain = plan.instantiate(3, [](const QString &) { return 4; });
    EXPECT_EQ(chain.first().param("TokenAmount"), "4");
}

TEST(RepeatEachHistoryAmount, OtherPlayerCountsStayManual)
{
    EXPECT_FALSE(
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$Bogus").isSupported());
}

TEST(RepeatEachHistoryAmount, CardsDrawnBecomesTheTargetedPlayersHistory)
{
    const auto plan = planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$CardsDrawn");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "TargetedPlayer$CardsDrawn");
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachHistoryAmount, HistoryModifiersCarryOver)
{
    auto plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$LifeLostThisTurn/Twice");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.amounts.first().stat, "TargetedPlayer$LifeLostThisTurn/Twice");
    plan = planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$CardsDrawn/HalfUp");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.amounts.first().stat, "TargetedPlayer$CardsDrawn/HalfUp");
    EXPECT_FALSE(
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$LifeLostThisTurn/Bogus")
            .isSupported());
}

TEST(RepeatEachHistoryAmount, ATokenSubLeavesAGraveyardCountAlone)
{
    const QString graveyard = "Count$ValidGraveyard Creature.RememberedPlayerCtrl";
    const QString token = "DB$ Token | TokenAmount$ X | TokenScript$ tombspawn | TokenOwner$ Player.IsRemembered";
    const auto plan = planFor(token, graveyard, "Player");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_TRUE(plan.amounts.first().stat.startsWith("TargetedPlayer$ValidGraveyard "));
    const rules::ScriptAbility tokenLink = rules::ScriptAbility::parse("DB$ Token | TokenScript$ tombspawn");
    const rules::ScriptAbility other = rules::ScriptAbility::parse("DB$ Destroy | ValidTgts$ Creature");
    EXPECT_FALSE(plan.countsDisturbedBy({tokenLink})) << "a token enters the battlefield, not a graveyard";
    EXPECT_TRUE(plan.countsDisturbedBy({other})) << "any other earlier link still counts as a write";
    EXPECT_TRUE(plan.countsDisturbedBy({tokenLink, other}));
}

TEST(RepeatEachHistoryAmount, ATokenSubStillWritesTheBattlefieldCount)
{
    // #2239: tokens for the iteration player only change that player's count, which its pass read before running.
    const auto scoped = planFor("DB$ Token | TokenAmount$ X | TokenScript$ tombspawn | TokenOwner$ Player.IsRemembered",
                                "Count$Valid Creature.RememberedPlayerCtrl", "Player");
    EXPECT_TRUE(scoped.isSupported()) << scoped.reasons.join(",").toStdString();
    // Tokens for the caster land on a board another pass counts.
    const auto plan = planFor("DB$ Token | TokenAmount$ X | TokenScript$ tombspawn",
                              "Count$Valid Creature.RememberedPlayerCtrl", "Player");
    EXPECT_FALSE(plan.isSupported()) << "the tokens would change the battlefield count";
    ASSERT_TRUE(plan.reasons.join(",").contains("after-iteration")) << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachHistoryAmount, ANonTokenSubWritesTheGraveyardCount)
{
    const auto plan = planFor("DB$ Destroy | Defined$ Remembered | Amount$ X",
                              "Count$ValidGraveyard Creature.RememberedPlayerCtrl", "Player");
    EXPECT_FALSE(plan.isSupported());
}

TEST(RepeatEachHistoryAmount, AnEarlierLoseLifeDisturbsTheLifeLostCount)
{
    const auto plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$LifeLostThisTurn");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const rules::ScriptAbility lose = rules::ScriptAbility::parse("DB$ LoseLife | Defined$ Player | LifeAmount$ 2");
    EXPECT_TRUE(plan.countsDisturbedBy({lose}));
    EXPECT_FALSE(plan.countsDisturbedBy({}));
}

TEST(RepeatEachHistoryAmount, AnEarlierDrawDisturbsTheCardsDrawnCount)
{
    const auto plan = planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$CardsDrawn");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const rules::ScriptAbility draw = rules::ScriptAbility::parse("DB$ Draw | Defined$ Player | NumCards$ 1");
    EXPECT_TRUE(plan.countsDisturbedBy({draw}));
}

namespace
{

/// Molten Psyche's shape: shuffle hand away, draw the remembered amount, damage by the drawn count, plus @p extra.
rules::RepeatEachPlan psycheLike(const QString &next, bool otherDrawFirst = false,
                                 const QString &suffix = QString())
{
    QMap<QString, QString> svars{{"A", "DB$ ChangeZoneAll | Defined$ Player.IsRemembered | Origin$ Hand | Destination$ "
                                       "Library | LibraryPosition$ -1 | Shuffle$ True | "
                                       "RememberChanged$ True | SubAbility$ B"},
                                 {"B", "DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ " +
                                           QString(otherDrawFirst ? "F" : "C")},
                                 {"F", "DB$ Draw | NumCards$ 1 | Defined$ Player.Opponent | SubAbility$ C"},
                                 {"C", "DB$ DealDamage | Defined$ Player.Opponent+IsRemembered | NumDmg$ Y | "
                                       "ConditionPresent$ Artifact.YouCtrl | ConditionCompare$ GE3 | SubAbility$ " +
                                           next},
                                 {"Z", "DB$ Cleanup | ClearRemembered$ True"},
                                 {"D", "DB$ Draw | NumCards$ 1 | Defined$ Player.Opponent | SubAbility$ Z"},
                                 {"X", "Remembered$Amount"},
                                 {"Y", "PlayerCountRemembered$CardsDrawn" + suffix}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ A"), svars);
}

} // namespace

TEST(RepeatEachHistoryAmount, ThePassesOwnDrawIsNotAConflictForCardsDrawn)
{
    const auto plan = psycheLike("Z");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachHistoryAmount, ADrawOfAnotherPlayerAfterTheDamageStaysRefused)
{
    EXPECT_FALSE(psycheLike("D").isSupported());
}

TEST(RepeatEachHistoryAmount, ADrawOfAnotherPlayerBeforeTheDamageStaysRefused)
{
    EXPECT_FALSE(psycheLike("Z", true).isSupported());
}

TEST(RepeatEachHistoryAmount, ASuffixedCardsDrawnCountStaysRefusedAfterThePassDraw)
{
    const auto plan = psycheLike("Z", false, "/Twice");
    EXPECT_FALSE(plan.isSupported());
}
