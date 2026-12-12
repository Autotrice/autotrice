// Rules tests for Ascend and City's Blessing (CR 702.131); scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{

TEST(BlessingRules, StaticConditionReadsDesignationNotBattlefieldCount)
{
    const StaticCondition c = StaticCondition::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ 2 | Condition$ Blessing")));
    ASSERT_TRUE(c.conditional);
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.named, QStringLiteral("Blessing"));

    BoardView board;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);

    // Ten controlled permanents without the designation still evaluates to No.
    for (int i = 0; i < 10; ++i) {
        CardFacts perm;
        perm.youControl = true;
        board.battlefield.append(perm);
    }
    board.youHaveCitysBlessing = false;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);

    // Once gained, the designation stays Yes even with zero permanents on the battlefield.
    board.battlefield.clear();
    board.youHaveCitysBlessing = true;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
}

TEST(BlessingRules, CountExprEvaluatesBlessingBranches)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Blessing.2.1")}};
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), svars);
    ASSERT_TRUE(expr.isSupported());

    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());

    board.youHaveCitysBlessing = false;
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(1));

    board.youHaveCitysBlessing = true;
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(2));
}

TEST(BlessingRules, CombatRestrictionSupportsConditionBlessing)
{
    const CombatRestriction r = CombatRestriction::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | Condition$ Blessing")));
    ASSERT_TRUE(r.isSupported());
    EXPECT_EQ(r.condition.named, QStringLiteral("Blessing"));

    BoardView board;
    board.youHaveCitysBlessing = false;
    EXPECT_EQ(r.condition.evaluate(r.condition.measure(board, {})), Match::No);
    board.youHaveCitysBlessing = true;
    EXPECT_EQ(r.condition.evaluate(r.condition.measure(board, {})), Match::Yes);
}

TEST(BlessingRules, CardScriptSupportRecognizesAscendAndBlessingStatics)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Ascender\nTypes:Creature\nPT:2/2\nK:Ascend\n"
        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | Condition$ Blessing\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty());
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].parsed);
}

} // namespace
