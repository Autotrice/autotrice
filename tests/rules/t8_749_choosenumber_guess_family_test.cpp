// t8-749: a ChooseNumber whose number is drawn at random and not read back is only a roll; the later link's own
// Count$Random roll is the number, so the choice stays automated.
#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(T8_749ChooseNumber, RandomChoiceWithARandomCountReaderIsRead)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$Random.2.6"}};
    const ScriptAbility link = ScriptAbility::parse(
        "AB$ ChooseNumber | Cost$ 3 B | Min$ 2 | Max$ 6 | Defined$ You | Random$ True | SubAbility$ DBToken");
    EXPECT_FALSE(checkAbilityLink(link, false, &svars).contains("choosenumber:unused"));
}

TEST(T8_749ChooseNumber, ARandomChoiceNothingReadsStaysUnused)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ 2"}};
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseNumber | Min$ 2 | Max$ 6 | Random$ True | "
                                                      "SubAbility$ DBToken"),
                                 false, &svars)
                    .contains("choosenumber:unused"));
}

TEST(T8_749ChooseNumber, ANonRandomChoiceDoesNotCountACountRandomAsItsReader)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$Random.2.6"}};
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseNumber | Min$ 2 | Max$ 6 | SubAbility$ DBToken"),
                                 false, &svars)
                    .contains("choosenumber:unused"));
}
