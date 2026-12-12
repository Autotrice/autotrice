// Mode$ RolledDie parsing and matching (triggers/rolled_die.cpp).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

bool matchesRoll(const TriggerSpec &spec, int result, bool mine = true)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(spec.event);
    TriggerContext context;
    context.subjectIsController = mine;
    context.rolledResult = result;
    return rule && rule->matches(spec, context);
}

} // namespace

TEST(RolledDieSpec, ParsesAnyRollByYou)
{
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ RolledDie | ValidPlayer$ You | Execute$ X | TriggerZones$ Battlefield"));
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.event, TriggerSpec::Event::RolledDie);
    EXPECT_TRUE(matchesRoll(spec, 4));
    EXPECT_FALSE(matchesRoll(spec, 4, false));
}

TEST(RolledDieSpec, ResultFilters)
{
    const TriggerSpec ge = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ GE4 | Execute$ X"));
    ASSERT_TRUE(ge.supported());
    EXPECT_FALSE(matchesRoll(ge, 3));
    EXPECT_TRUE(matchesRoll(ge, 4));
    const TriggerSpec list = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ 1,2 | Execute$ X"));
    ASSERT_TRUE(list.supported());
    EXPECT_TRUE(matchesRoll(list, 2));
    EXPECT_FALSE(matchesRoll(list, 3));
    const TriggerSpec le = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LE3 | Execute$ X"));
    EXPECT_TRUE(matchesRoll(le, 3));
    EXPECT_FALSE(matchesRoll(le, 4));
}

TEST(RolledDieSpec, UnsetResultNeverSatisfiesFilters)
{
    const TriggerSpec le = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LE3 | Execute$ X"));
    ASSERT_TRUE(le.supported());
    EXPECT_FALSE(matchesRoll(le, -1));
    const TriggerSpec lt = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LT3 | Execute$ X"));
    EXPECT_FALSE(matchesRoll(lt, -1));
}

TEST(RolledDieSpec, UntrackedFormsStayManual)
{
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ Highest | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | ValidSides$ 6 | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | RolledToVisitAttractions$ True | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDieOnce | ValidPlayer$ You | Execute$ X")).supported());
}
