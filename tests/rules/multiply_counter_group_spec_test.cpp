// Spec support for MultiplyCounter over a Defined$ Valid group (SP$/DB$/AB$) and the refusal reasons.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const QString &abilityLines)
{
    return checkSupport(
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + abilityLines).faces[0]);
}

bool supported(const char *ability)
{
    const FaceSupport s = support(QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) + QLatin1Char('\n'));
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

/// Refused with a recorded reason: the reasons are what feeds gaplog::recordGap and the coverage report.
bool refusedWithReason(const char *ability)
{
    const FaceSupport s = support(QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) + QLatin1Char('\n'));
    return s.abilities.size() == 1 && !s.abilities[0].supported && !s.abilities[0].reasons.isEmpty();
}
} // namespace

TEST(MultiplyCounterGroupSpecTest, ValidGroupWithAndWithoutCounterType)
{
    EXPECT_TRUE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl"));
    EXPECT_TRUE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1"));
    EXPECT_TRUE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1 | Multiplier$ 3"));
    EXPECT_TRUE(supported("MultiplyCounter | Defined$ Valid Permanent.YouCtrl"));
}

TEST(MultiplyCounterGroupSpecTest, OutOfScopeFormsStayManual)
{
    EXPECT_TRUE(refusedWithReason("MultiplyCounter | Defined$ You"));
    EXPECT_TRUE(refusedWithReason("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ Any"));
    EXPECT_TRUE(refusedWithReason("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1,M1M1"));
    EXPECT_TRUE(refusedWithReason("MultiplyCounter | Defined$ Valid Creature.YouCtrl | Multiplier$ X"));
    EXPECT_TRUE(refusedWithReason("MultiplyCounter | Defined$ Valid Creature.NoSuchProperty"));
}

TEST(MultiplyCounterGroupSpecTest, SubAbilityAndActivatedFormsAreSupported)
{
    const FaceSupport ab =
        support(QStringLiteral("A:AB$ MultiplyCounter | Cost$ 0 | Defined$ Valid Permanent.YouCtrl\n"));
    ASSERT_EQ(ab.abilities.size(), 1);
    EXPECT_TRUE(ab.abilities[0].supported);
    const FaceSupport db = support(QStringLiteral("A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ D\n"
                                                  "SVar:D:DB$ MultiplyCounter | Defined$ Valid Creature.YouCtrl\n"));
    ASSERT_FALSE(db.abilities.isEmpty());
    for (const AbilitySupport &a : db.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(';')).toStdString();
    }
    const FaceSupport bad = support(QStringLiteral("A:AB$ MultiplyCounter | Cost$ 0 | Defined$ You\n"));
    ASSERT_EQ(bad.abilities.size(), 1);
    EXPECT_FALSE(bad.abilities[0].supported);
    EXPECT_FALSE(bad.abilities[0].reasons.isEmpty());
}
