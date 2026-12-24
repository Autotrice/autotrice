// TRAIN-T8-243-AMOUNT-AND-COUNT-READER-SMALLER-KEYS-PART-P3: Focused slice tests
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

TEST(T8243AmountAndCountReaderSmallerKeysPartP3Test, ExploreNumIntegerAndExpression)
{
    EXPECT_TRUE(supported("Explore | Defined$ Self | Num$ 2"));
    EXPECT_TRUE(supported("Explore | Defined$ Self | Num$ X", "SVar:X:Count$xPaid\n"));
    EXPECT_FALSE(supported("Explore | Defined$ Self | Num$ 0"));
    EXPECT_FALSE(supported("Explore | Defined$ Self | Num$ Nonsense"));
}

TEST(T8243AmountAndCountReaderSmallerKeysPartP3Test, DealDamageIgnoresCounterNumHint)
{
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Any | NumDmg$ 4 | CounterNum$ 4"));
}
