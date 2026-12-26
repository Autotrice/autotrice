// t8-116: mana whose amount or colours come from remembered facts. Kyren Toy's `Amount$ Y` (`SVar$X/Plus.1` over the
// paid X) reads on the storage path. Made-up scripts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
ManaAbility parseFirst(const char *text)
{
    const auto face = CardScript::parse(QString::fromLatin1(text)).faces[0];
    return manaAbilities(face).value(0);
}
} // namespace

TEST(T8116ManaX, XPlusOneOnTheStoragePathAddsOneToTheCounters)
{
    const ManaAbility a = parseFirst("Name:N\nTypes:Artifact\n"
                                     "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y\n"
                                     "SVar:Y:SVar$X/Plus.1\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(a.isSupported());
    EXPECT_EQ(a.xCounter, QStringLiteral("CHARGE"));
    EXPECT_TRUE(a.xAddsBase);
    EXPECT_EQ(a.amount, 1);
    EXPECT_EQ(a.fixed, QStringLiteral("C"));
}

TEST(T8116ManaX, PlusTwoKeepsTheBaseAmount)
{
    const ManaAbility a = parseFirst("Name:N\nTypes:Artifact\n"
                                     "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y\n"
                                     "SVar:Y:SVar$X/Plus.2\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(a.isSupported());
    EXPECT_TRUE(a.xAddsBase);
    EXPECT_EQ(a.amount, 2);
}

TEST(T8116ManaX, OtherAmountSVarsStayRefused)
{
    // X is not the paid X.
    EXPECT_FALSE(parseFirst("Name:N\nTypes:Artifact\n"
                            "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y\n"
                            "SVar:Y:SVar$X/Plus.1\nSVar:X:Count$Valid Creature\n")
                     .isSupported());
    // Times, not Plus.
    EXPECT_FALSE(parseFirst("Name:N\nTypes:Artifact\n"
                            "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y\n"
                            "SVar:Y:SVar$X/Times.2\nSVar:X:Count$xPaid\n")
                     .isSupported());
}
