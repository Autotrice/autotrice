// Card-valued references, part 5: SetState reads a `Valid <selector>` set ("transform all Humans"). Scripts are the
// shapes of printed cards, not their names.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ") + ability + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8278P5, SetStateReadsValidSelectorSet)
{
    EXPECT_TRUE(supported(QStringLiteral("SetState | Defined$ Valid Creature.Human | Mode$ Transform")));
    EXPECT_TRUE(supported(QStringLiteral("SetState | Defined$ Valid Creature.YouCtrl | Mode$ Transform")));
}

TEST(T8278P5, SetStateUnknownSelectorWordStaysManual)
{
    EXPECT_FALSE(supported(QStringLiteral("SetState | Defined$ Valid Creature.NoSuchWordAtAll | Mode$ Transform")));
}
