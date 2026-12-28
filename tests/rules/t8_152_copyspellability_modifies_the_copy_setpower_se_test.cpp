// CopySpellAbility copy exceptions: SetPower$, SetToughness$, AddTypes$ and SetColor$ are read on a spell copy.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U\nTypes:Instant\nA:SP$ CopySpellAbility | "
                                        "Defined$ TriggeredSpellAbility | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(CopySpellModifies, ParserReadsTheExceptions)
{
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(ScriptAbility::parse(QStringLiteral("DB$ CopySpellAbility | Defined$ "
                                                                    "TriggeredSpellAbility | SetPower$ 1 | "
                                                                    "SetToughness$ 1 | AddTypes$ Creature & Fish | "
                                                                    "SetColor$ Red")),
                                {}, spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.setsPower);
    EXPECT_EQ(spec.setPower, 1);
    EXPECT_TRUE(spec.setsToughness);
    EXPECT_EQ(spec.setToughness, 1);
    EXPECT_EQ(spec.addTypes, (QStringList{"Creature", "Fish"}));
    EXPECT_EQ(spec.setColors, QStringList{"Red"});
}

TEST(CopySpellModifies, CardsAreSupported)
{
    EXPECT_TRUE(supported("SetPower$ 1 | SetToughness$ 1 | AddTypes$ Spirit"));
    EXPECT_TRUE(supported("AddTypes$ Artifact"));
    EXPECT_TRUE(supported("SetColor$ Red"));
}

TEST(CopySpellModifies, ComputedValuesStayManual)
{
    EXPECT_FALSE(supported("SetColor$ ChosenColor"));
    EXPECT_FALSE(supported("AddTypes$ Chosen!Type"));
}
