/** @file t5_repeateach_amounts_test.cpp
 *  @brief t5a-repeateach-amounts: a count of the iteration player's cards is read per iteration by more inner links
 *         (Draw, Mill, Discard, DamageAll, PutCounter, Dig, Mana, PeekAndReveal, ChangeZone), and may sit on any link
 *         of the iteration when nothing earlier in it changes what it counts. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

const QString kRepeat = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");
const QString kCount = QStringLiteral("Count$Valid Creature.RememberedPlayerCtrl");

rules::RepeatEachPlan planFor(const QString &sub, const QString &sub2 = {})
{
    QMap<QString, QString> svars{{"DBA", sub}, {"X", kCount}};
    if (!sub2.isEmpty()) {
        svars.insert("DBA", sub + QStringLiteral(" | SubAbility$ DBB"));
        svars.insert("DBB", sub2);
    }
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
}

} // namespace

TEST(RepeatEachAmounts, MoreLinksTakeAPerIterationCount)
{
    for (const char *link : {"DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X",
                             "DB$ Discard | Defined$ Player.IsRemembered | NumCards$ X | Mode$ TgtChoose",
                             "DB$ DamageAll | ValidPlayers$ Player.IsRemembered | NumDmg$ X"}) {
        const rules::RepeatEachPlan plan = planFor(QString::fromLatin1(link));
        EXPECT_TRUE(plan.isSupported()) << link << " => " << plan.reasons.join(',').toStdString();
        ASSERT_EQ(plan.amounts.size(), 1) << link;
        EXPECT_TRUE(plan.amounts.first().count);
    }
}

TEST(RepeatEachAmounts, TheCountIsWrittenIntoTheLinkPerPlayer)
{
    const rules::RepeatEachPlan plan = planFor("DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X");
    ASSERT_EQ(plan.amounts.size(), 1);
    const auto first = plan.instantiate(1, [](const QString &) { return 2; });
    const auto second = plan.instantiate(2, [](const QString &) { return 5; });
    EXPECT_EQ(first.first().param("NumCards"), "2");
    EXPECT_EQ(second.first().param("NumCards"), "5");
}

TEST(RepeatEachAmounts, ACountMayReadOnALaterLinkWhenNothingBeforeItChangesIt)
{
    const rules::RepeatEachPlan plan = planFor("DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1",
                                               "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().link, 1);
}

TEST(RepeatEachAmounts, ACountThatAnEarlierLinkOfTheIterationChangesStaysManual)
{
    const rules::RepeatEachPlan plan = planFor("DB$ Sacrifice | Defined$ Player.IsRemembered | SacValid$ Creature",
                                               "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X");
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:LoseLife.LifeAmount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachAmounts, APlayerStatOnALaterLinkStaysManual)
{
    QMap<QString, QString> svars{
        {"DBA", "DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1 | SubAbility$ DBB"},
        {"DBB", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"X", "PlayerCountRemembered$LifeTotal"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:LoseLife.LifeAmount.after-effect")));
}

TEST(RepeatEachAmounts, ACardsDrawnCountAfterADrawStaysManual)
{
    // X is read before the pass, so the second Draw would use the pre-draw total instead of the first Draw's.
    QMap<QString, QString> svars{{"DBA", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1 | SubAbility$ DBB"},
                                 {"DBB", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X"},
                                 {"X", "PlayerCountRemembered$CardsDrawn"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Draw.NumCards.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachAmounts, ALifeLostCountAfterALoseLifeStaysManual)
{
    QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3 | SubAbility$ DBB"},
        {"DBB", "DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X"},
        {"X", "PlayerCountRemembered$LifeLostThisTurn"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:LoseLife.LifeAmount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachAmounts, ATurnHistoryCountMayFollowALinkThatLeavesItAlone)
{
    // GainLife writes life, which a CardsDrawn count doesn't read.
    QMap<QString, QString> svars{
        {"DBA", "DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1 | SubAbility$ DBB"},
        {"DBB", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X"},
        {"X", "PlayerCountRemembered$CardsDrawn"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachAmounts, ATurnHistoryCountOnTheLeadingLinkIgnoresLaterLinks)
{
    // X is read before the pass, which is what the leading link sees; the later Draw can't make it stale.
    QMap<QString, QString> svars{{"DBA", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X | SubAbility$ DBB"},
                                 {"DBB", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1"},
                                 {"X", "PlayerCountRemembered$CardsDrawn"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachAmounts, ACountSumOfTheFrameIsLeftToTheResolver)
{
    // `Count$Valid <sel>$CardPower` sums a property over the matching cards: the plan cannot bake it, but the
    // resolver reads it while the pass runs, with the pass player framed.
    QMap<QString, QString> svars{{"DBA", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X"},
                                 {"X", "Count$Valid Creature.RememberedPlayerCtrl$CardPower"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}
