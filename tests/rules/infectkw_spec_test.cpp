// Infect keyword forms: printed K:Infect and Infect granted by Pump, a Continuous static, Animate or taken away by
// Debuff are all judged supported; what the server can't apply (Infect with a parameter, Phyrexian Unlife's
// InfectDamage static) stays manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const QString &body)
{
    return checkSupport(CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\n") + body).faces[0]);
}

bool supported(const char *body)
{
    const FaceSupport s = check(QString::fromLatin1(body));
    for (const KeywordSupport &k : s.keywordLines) {
        if (!k.reasons.isEmpty()) {
            return false;
        }
    }
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.vetoed;
}
} // namespace

TEST(InfectkwSpecTest, PrintedInfect)
{
    EXPECT_TRUE(supported("Types:Creature Rat\nPT:2/2\nK:Infect\n"));
    EXPECT_TRUE(supported("Types:Creature Rat\nPT:2/2\nK:Infect\nK:Flying\n"));
}

TEST(InfectkwSpecTest, GrantedByPump)
{
    EXPECT_TRUE(supported("Types:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Infect\n"));
    EXPECT_TRUE(supported("Types:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | KW$ Flying & Infect\n"));
    EXPECT_FALSE(supported("Types:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Infect:1\n"));
}

TEST(InfectkwSpecTest, GrantedByStatic)
{
    EXPECT_TRUE(supported("Types:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Infect\n"));
    EXPECT_TRUE(
        supported("Types:Creature Rat\nPT:1/1\nS:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Infect\n"));
}

TEST(InfectkwSpecTest, GrantedByAnimateAndRemovedByDebuff)
{
    EXPECT_TRUE(supported("Types:Instant\nA:SP$ Animate | ValidTgts$ Creature | Keywords$ Infect\n"));
    EXPECT_TRUE(supported("Types:Instant\nA:SP$ Debuff | ValidTgts$ Creature | Keywords$ Infect\n"));
}

TEST(InfectkwSpecTest, InfectDamageStaticStaysManual)
{
    EXPECT_FALSE(
        supported("Types:Enchantment\nS:Mode$ InfectDamage | ValidTarget$ You | Description$ As though infect.\n"));
}
