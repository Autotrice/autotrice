// t8-808: `Draw` with `ManaRestriction$ ChosenColor` (Throne of Eldraine: "Spend only mana of the chosen color to
// activate this ability"). Read on an activated ability only; any other value or kind stays manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:5\nTypes:Artifact\n") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8808DrawManaRestriction, AnActivatedDrawPaidOnlyWithTheChosenColorIsSupported)
{
    EXPECT_TRUE(supported("A:AB$ Draw | Cost$ 3 T | NumCards$ 2 | ManaRestriction$ ChosenColor"));
}

TEST(T8808DrawManaRestriction, AnotherRestrictionOrAnEmptyOneStaysManual)
{
    EXPECT_FALSE(supported("A:AB$ Draw | Cost$ 3 T | NumCards$ 2 | ManaRestriction$ Treasure"));
    EXPECT_FALSE(supported("A:AB$ Draw | Cost$ 3 T | NumCards$ 2 | ManaRestriction$ "));
}

TEST(T8808DrawManaRestriction, ASpellDrawHasNoActivationToRestrict)
{
    EXPECT_FALSE(supported("A:SP$ Draw | Cost$ 3 | NumCards$ 2 | ManaRestriction$ ChosenColor"));
}

TEST(T8808DrawManaRestriction, ADrawWithoutTheRestrictionIsUnchanged)
{
    EXPECT_TRUE(supported("A:AB$ Draw | Cost$ 3 T | NumCards$ 2"));
}
