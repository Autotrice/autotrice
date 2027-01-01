// Made-up static lines in Forge syntax; no real card text.
#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
StaticCondition parse(const char *line)
{
    return StaticCondition::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}
} // namespace

TEST(StaticConditionBlockers, UnsupportedConditionGivesItsParseReasons)
{
    const StaticCondition c = parse("Mode$ Continuous | AddPower$ 1 | Condition$ TestNeverSupported");
    const QMap<QString, QString> svars;
    EXPECT_EQ(c.blockers(svars), c.reasons);
    EXPECT_TRUE(c.blockers(svars).contains("param:Continuous.Condition"));
    EXPECT_FALSE(c.measurable(svars));
    EXPECT_FALSE(c.measurable(&svars));
    EXPECT_FALSE(c.measurable(static_cast<const QMap<QString, QString> *>(nullptr)));
}

TEST(StaticConditionBlockers, MissingSVarIsABlockerAndNullSVarsSkipsTheCheck)
{
    const StaticCondition c =
        parse("Mode$ Continuous | AddPower$ 1 | CheckSVar$ Nope | SVarCompare$ GE1");
    ASSERT_TRUE(c.isSupported());
    const QMap<QString, QString> none;
    EXPECT_EQ(c.blockers(none), c.unmeasurable(none));
    EXPECT_FALSE(c.blockers(none).isEmpty());
    EXPECT_FALSE(c.measurable(none));
    EXPECT_FALSE(c.measurable(&none));
    // No SVars to look in: only support is judged.
    EXPECT_TRUE(c.measurable(static_cast<const QMap<QString, QString> *>(nullptr)));
}

TEST(StaticConditionBlockers, MeasurableConditionHasNoBlockers)
{
    const StaticCondition c = parse("Mode$ Continuous | AddPower$ 1 | CheckSVar$ X | SVarCompare$ GE1");
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"}};
    EXPECT_TRUE(c.blockers(svars).isEmpty()) << c.blockers(svars).join(',').toStdString();
    EXPECT_TRUE(c.measurable(svars));
    EXPECT_TRUE(c.measurable(&svars));
    const StaticCondition plain = parse("Mode$ Continuous | AddPower$ 1");
    EXPECT_TRUE(plain.blockers(svars).isEmpty());
}
