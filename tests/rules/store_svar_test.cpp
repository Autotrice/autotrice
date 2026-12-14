// StoreSVar: literal numbers and `Name/Plus.N` style updates are supported; other shapes stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(StoreSvar, NumberLiteralSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0").isEmpty());
}

TEST(StoreSvar, CountSvarArithmeticSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ X/Plus.1").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ N | Type$ CountSVar | Expression$ N/Times.2").isEmpty());
}

TEST(StoreSvar, OtherShapesStayManual)
{
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Y/Plus.1").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Y").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ Y").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0 | UnlessCost$ Y | UnlessPayer$ You")
                     .isEmpty());
}
