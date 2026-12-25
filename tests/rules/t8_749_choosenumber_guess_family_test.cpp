// t8-749: as in Forge, Count$Random.A.B rolls anew and never reads the number ChooseNumber picked. A random pick
// whose only "reader" is one stays refused (manual): running it would announce one number and use another.
// Scripts are made-up cards.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(T8_749ChooseNumber, RandomChoiceWithARandomCountReaderStaysUnused)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$Random.2.6"}};
    const ScriptAbility link = ScriptAbility::parse(
        "AB$ ChooseNumber | Cost$ 3 B | Min$ 2 | Max$ 6 | Defined$ You | Random$ True | SubAbility$ DBToken");
    // Random$ True and Count$Random are both read on their own: the missing reader is the one reason.
    EXPECT_EQ(checkAbilityLink(link, false, &svars), QStringList{"choosenumber:unused"});
}

TEST(T8_749ChooseNumber, ACardWithOnlyARandomCountReaderStaysManual)
{
    const CardFace face = CardScript::parse("Name:Test\nManaCost:B\nTypes:Enchantment\n"
                                            "A:AB$ ChooseNumber | Cost$ B | Min$ 2 | Max$ 6 | Random$ True | "
                                            "SubAbility$ DBToken\n"
                                            "SVar:DBToken:DB$ Token | TokenScript$ b_x_x_zombie | TokenPower$ X | "
                                            "TokenToughness$ X\nSVar:X:Count$Random.2.6\n")
                              .faces[0];
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_EQ(support.abilities[0].reasons, QStringList{"choosenumber:unused"});
}

TEST(T8_749ChooseNumber, ARandomChoiceReadAsChosenNumberIsRead)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$ChosenNumber"}};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseNumber | Min$ 2 | Max$ 6 | Random$ True | "
                                                    "SubAbility$ DBToken"),
                               false, &svars),
              QStringList());
}

TEST(T8_749ChooseNumber, ANonRandomChoiceDoesNotCountACountRandomAsItsReader)
{
    const QMap<QString, QString> svars = {{"DBToken", "DB$ Token | TokenPower$ X"}, {"X", "Count$Random.2.6"}};
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseNumber | Min$ 2 | Max$ 6 | SubAbility$ DBToken"),
                                 false, &svars)
                    .contains("choosenumber:unused"));
}
