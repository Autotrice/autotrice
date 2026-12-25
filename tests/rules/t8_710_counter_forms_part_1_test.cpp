// CounterNumPerDefined$: each subject gets an amount worked out with that subject as the source. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8710CounterFormsPart1Test, PerDefinedToughnessOnEachCreature)
{
    EXPECT_TRUE(supported("PutCounter | Defined$ Valid Creature.YouCtrl+Other | CounterType$ P1P1 | "
                          "CounterNumPerDefined$ X",
                          "SVar:X:Count$CardToughness"));
}

TEST(T8710CounterFormsPart1Test, PerDefinedOnTargets)
{
    EXPECT_TRUE(supported("PutCounter | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | Defined$ Targeted | "
                          "CounterType$ P1P1 | CounterNumPerDefined$ X",
                          "SVar:X:Count$CardNumColors"));
}

TEST(T8710CounterFormsPart1Test, PerDefinedRefusesUnreadableAmountAndMixedForms)
{
    EXPECT_FALSE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNumPerDefined$ Y"));
    EXPECT_FALSE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | CounterNumPerDefined$ X",
                           "SVar:X:Count$CardToughness"));
    EXPECT_FALSE(supported("PutCounter | Defined$ Self | CounterType$ P1P1,M1M1 | CounterNumPerDefined$ X",
                           "SVar:X:Count$CardToughness"));
    EXPECT_FALSE(supported("PutCounter | Defined$ Self | CounterType$ Poison | CounterNumPerDefined$ X",
                           "SVar:X:Count$CardToughness"));
}
