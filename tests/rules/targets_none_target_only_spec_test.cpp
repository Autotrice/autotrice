// A1: targets:none in target_only.cpp: A1: targets:none in target_only.cpp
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

TEST(TargetsNoneTargetOnlySpecTest, NoTargetAndNoDefinedStaysManual)
{
    EXPECT_FALSE(supported("TargetOnly"));
    EXPECT_FALSE(supported("TargetOnly | RememberObjects$ Targeted"));
}

TEST(TargetsNoneTargetOnlySpecTest, DefinedFormsTheServerResolvesAreSupported)
{
    EXPECT_TRUE(supported("TargetOnly | Defined$ Self"));
    EXPECT_TRUE(supported("TargetOnly | Defined$ Self | RememberObjects$ Targeted"));
    EXPECT_TRUE(supported("TargetOnly | Defined$ Remembered | RememberTargets$ True"));
    EXPECT_TRUE(supported("TargetOnly | Defined$ TriggeredCard | RememberObjects$ ThisTargetedCard"));
    EXPECT_TRUE(supported("TargetOnly | Defined$ You"));
}

TEST(TargetsNoneTargetOnlySpecTest, UnsupportedDefinedFormsStayManual)
{
    EXPECT_FALSE(supported("TargetOnly | Defined$ Bogus"));
    EXPECT_FALSE(supported("TargetOnly | Defined$ Opponent"));
    EXPECT_FALSE(supported("TargetOnly | Defined$ Enchanted"));
    // A player has no card to remember.
    EXPECT_FALSE(supported("TargetOnly | Defined$ You | RememberObjects$ Targeted"));
    // The other TargetOnly refusals are unchanged.
    EXPECT_FALSE(supported("TargetOnly | Defined$ Self | Origin$ Graveyard"));
    EXPECT_FALSE(supported("TargetOnly | Defined$ Self | RememberObjects$ TargetedController"));
}

TEST(TargetsNoneTargetOnlySpecTest, ChainedAfterADefinedLink)
{
    EXPECT_TRUE(supported("TargetOnly | Defined$ Self | RememberObjects$ Targeted | SubAbility$ DBCounter",
                          "SVar:DBCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
}
