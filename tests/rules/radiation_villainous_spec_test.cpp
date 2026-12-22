// W23-8: api:Radiation reads as a player-counter PutCounter; api:VillainousChoice reads as a remembered-chooser
// GenericChoice; api:Bookkeeping stays manual. Scripts are made-up cards.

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

TEST(RadiationVillainousSpecTest, RadiationOnPlayersIsSupported)
{
    EXPECT_TRUE(supported("Radiation | Num$ 3"));
    EXPECT_TRUE(supported("Radiation | Defined$ You | Num$ 2"));
    EXPECT_TRUE(supported("Radiation | Defined$ Opponent | Num$ 1"));
    EXPECT_TRUE(supported("Radiation"));
}

TEST(RadiationVillainousSpecTest, RadiationReadsAsPlayerCounter)
{
    const ScriptAbility a = ScriptAbility::parse(QStringLiteral("SP$ Radiation | Defined$ Opponent | Num$ 4"));
    EXPECT_EQ(a.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(a.param(QStringLiteral("CounterType")), QStringLiteral("Radiation"));
    EXPECT_EQ(a.param(QStringLiteral("CounterNum")), QStringLiteral("4"));
    EXPECT_EQ(a.param(QStringLiteral("Defined")), QStringLiteral("Opponent"));
    const ScriptAbility bare = ScriptAbility::parse(QStringLiteral("SP$ Radiation"));
    EXPECT_EQ(bare.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    EXPECT_EQ(bare.param(QStringLiteral("Defined")), QStringLiteral("You"));
}

TEST(RadiationVillainousSpecTest, RadiationUnreadableFormsStayManual)
{
    EXPECT_FALSE(supported("Radiation | Num$ Z", ""));
    EXPECT_FALSE(supported("Radiation | Defined$ Bogus | Num$ 1"));
    EXPECT_FALSE(supported("Radiation | Num$ 1 | Mystery$ True"));
}

TEST(RadiationVillainousSpecTest, VillainousChoiceIsAChoiceBetweenSVars)
{
    // Each Defined$ player picks one Choices$ SVar; the picked chain runs for the caster with the chooser as
    // Remembered (T5B-API-VILLAINOUS-CHOICE).
    const char *svars = "SVar:One:DB$ LoseLife | Defined$ You | LifeAmount$ 3\n"
                        "SVar:Two:DB$ Mill | Defined$ You | NumCards$ 3\n";
    EXPECT_TRUE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Two", svars));
    EXPECT_TRUE(supported("VillainousChoice | Defined$ You | Choices$ One,Two", svars));
    EXPECT_FALSE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Missing", svars));
    EXPECT_FALSE(supported("VillainousChoice | Defined$ Opponent", svars));
    const ScriptAbility a =
        ScriptAbility::parse(QStringLiteral("SP$ VillainousChoice | Defined$ Opponent | Choices$ One,Two"));
    EXPECT_EQ(a.api, QStringLiteral("GenericChoice"));
    EXPECT_EQ(a.param(QStringLiteral("TempRemember")), QStringLiteral("Chooser"));
}

TEST(RadiationVillainousSpecTest, BookkeepingReadsRememberObjectsOnly)
{
    // RememberObjects$ is read by the bookkeeping memory links. #2251 made ImprintCards$ one of them too; the
    // NoteCards$ note store is still not kept by the server.
    EXPECT_TRUE(supported("Bookkeeping | RememberObjects$ You"));
    EXPECT_TRUE(supported("Bookkeeping | ImprintCards$ Self"));
    EXPECT_FALSE(supported("Bookkeeping | NoteCards$ Self"));
}

TEST(RadiationVillainousSpecTest, BothOpponentFormsAreSupported)
{
    EXPECT_TRUE(supported("Radiation | Defined$ Opponent | Num$ 1"));
    EXPECT_TRUE(supported("Radiation | Defined$ Player.Opponent | Num$ 1"));
}
