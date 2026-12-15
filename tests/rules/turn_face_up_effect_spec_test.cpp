// SetState Mode$ TurnFaceUp (Yarus): SetState Mode$ TurnFaceUp (Yarus)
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

TEST(TurnFaceUpEffectSpecTest, TurnFaceUpFormsAreSupported)
{
    EXPECT_TRUE(supported("SetState | ValidTgts$ Creature | Mode$ TurnFaceUp"));
    EXPECT_TRUE(supported("SetState | Defined$ Self | Mode$ TurnFaceUp"));
    // A sub-ability link (Yarus's DBTurnFaceUp): Remembered and Targeted are read by the shared resolver.
    for (const char *line : {"DB$ SetState | Defined$ Remembered | Mode$ TurnFaceUp",
                             "DB$ SetState | Defined$ Targeted | Mode$ TurnFaceUp"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line))), QStringList{}) << line;
    }
}

TEST(TurnFaceUpEffectSpecTest, OtherFormsStayManual)
{
    EXPECT_FALSE(supported("SetState | Defined$ Self | Mode$ Unspecialize"));
    EXPECT_FALSE(supported("SetState | ValidTgts$ Creature | Mode$ TurnFaceUp | Bogus$ 1"));
    EXPECT_FALSE(supported("SetState | Defined$ NoSuchThing | Mode$ TurnFaceUp"));
}
