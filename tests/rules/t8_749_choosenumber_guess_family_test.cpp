// t8-749: Count$Random.A.B rolls on its own and never reads the number ChooseNumber picked, so a random
// ChooseNumber whose only "reader" is a Count$Random stays unused (manual), however the pick was made.
#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(T8_749ChooseNumber, RandomChoiceWithARandomCountReaderStaysUnused)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$Random.2.6"}};
    const ScriptAbility link = ScriptAbility::parse(
        "AB$ ChooseNumber | Cost$ 3 B | Min$ 2 | Max$ 6 | Defined$ You | Random$ True | SubAbility$ DBToken");
    EXPECT_TRUE(checkAbilityLink(link, false, &svars).contains("choosenumber:unused"));
}

TEST(T8_749ChooseNumber, ARandomChoiceReadAsChosenNumberIsRead)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$ChosenNumber"}};
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseNumber | Min$ 2 | Max$ 6 | Random$ True | "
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
