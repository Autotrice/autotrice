// StoreSVar Calculate/CountSVar forms and conditions: StoreSVar Calculate/CountSVar forms and conditions
// Scripts are made-up cards.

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

const char *kSvars = "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Number$0\n";

TEST(StoreSvarFormsSpecTest, CalculateAndCountSvarFormsStaySupported)
{
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ Calculate | Expression$ X/Plus.X", kSvars));
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ Calculate | Expression$ X/Times.2", kSvars));
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ X/Minus.1", kSvars));
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ X/Minus.Bad", kSvars));
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Calculate | Expression$ Missing/Plus.1", kSvars));
}

TEST(StoreSvarFormsSpecTest, ConditionCheckSVarAndCompareSupported)
{
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ Y/Plus.1 | ConditionCheckSVar$ X | "
                          "ConditionSVarCompare$ LT2",
                          kSvars));
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionCheckSVar$ X", kSvars));
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionCheckSVar$ X | "
                          "ConditionSVarCompare$ GEY",
                          kSvars));
}

TEST(StoreSvarFormsSpecTest, UnreadableConditionsRefused)
{
    // A compare with no check, a check that can't be counted, and an unreadable compare all stay manual.
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionSVarCompare$ EQ1", kSvars));
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionCheckSVar$ Nope | "
                           "ConditionSVarCompare$ EQ1",
                           kSvars));
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionCheckSVar$ X | "
                           "ConditionSVarCompare$ Bogus",
                           kSvars));
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | ConditionCheckSVar$ X | "
                           "ConditionSVarCompare$ GENope",
                           kSvars));
}

TEST(StoreSvarFormsSpecTest, UnrelatedParamsStillRefused)
{
    EXPECT_FALSE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | Bogus$ Black", kSvars));
    // XColor$ only says how X is paid: read since #1882.
    EXPECT_TRUE(supported("StoreSVar | SVar$ Y | Type$ Number | Expression$ 4 | XColor$ Black", kSvars));
}
