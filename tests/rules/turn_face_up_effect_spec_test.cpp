// SetState Mode$ TurnFaceUp (face-down trigger effect)
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(TurnFaceUpEffectSpecTest, TurnFaceUpFormsAreSupported)
{
    EXPECT_TRUE(supported("SetState | ValidTgts$ Creature | Mode$ TurnFaceUp"));
    EXPECT_TRUE(supported("SetState | Defined$ Self | Mode$ TurnFaceUp"));
    // A sub-ability link (DBTurnFaceUp): Remembered and Targeted are read by the shared resolver.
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
