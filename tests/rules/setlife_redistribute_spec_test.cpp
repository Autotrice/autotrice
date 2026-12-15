// SetLife Redistribute$ with PlayerChoices$ and ChoiceAmount$ Any: SetLife Redistribute$ with PlayerChoices$ and
// ChoiceAmount$ Any Scripts are made-up cards.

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

const char *kForm =
    "SetLife | PlayerChoices$ Player | ChoiceAmount$ Any | ChoicePrompt$ Choose any number of players | "
    "Redistribute$ True";

TEST(SetlifeRedistributeSpecTest, FormIsSupported)
{
    EXPECT_TRUE(supported(kForm));
    EXPECT_TRUE(supported("SetLife | PlayerChoices$ Player | ChoiceAmount$ Any | Redistribute$ True"));
}

TEST(SetlifeRedistributeSpecTest, OtherFormsStayRefused)
{
    // No Redistribute$: a choice with no amount is still unsupported.
    EXPECT_FALSE(supported("SetLife | PlayerChoices$ Player | ChoiceAmount$ Any"));
    // Redistribute$ with anything but the written form.
    EXPECT_FALSE(supported("SetLife | PlayerChoices$ Opponent | ChoiceAmount$ Any | Redistribute$ True"));
    EXPECT_FALSE(supported("SetLife | PlayerChoices$ Player | ChoiceAmount$ 1 | Redistribute$ True"));
    EXPECT_FALSE(supported("SetLife | PlayerChoices$ Player | ChoiceAmount$ Any | Redistribute$ False"));
    EXPECT_FALSE(supported("SetLife | Redistribute$ True"));
    EXPECT_FALSE(supported("SetLife | Defined$ You | LifeAmount$ 5 | Redistribute$ True"));
    EXPECT_FALSE(supported("SetLife | PlayerChoices$ Player | ChoiceAmount$ Any | Redistribute$ True | Bogus$ 1"));
    // Plain SetLife is untouched.
    EXPECT_TRUE(supported("SetLife | Defined$ You | LifeAmount$ 5"));
}
