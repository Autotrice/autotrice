// MultiplyCounter over a Defined$ Valid group: MultiplyCounter over a Defined$ Valid group
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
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
    EXPECT_FALSE(supported("MultiplyCounter | Defined$ You"));
    EXPECT_FALSE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ Any"));
    EXPECT_FALSE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1,M1M1"));
    EXPECT_FALSE(supported("MultiplyCounter | Defined$ Valid Creature.YouCtrl | Multiplier$ X"));
    EXPECT_FALSE(supported("MultiplyCounter | Defined$ Valid Creature.NoSuchProperty"));
}
