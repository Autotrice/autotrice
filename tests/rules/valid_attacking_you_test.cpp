// Valid selector property attackingYou: Creature.attackingYou / Creature.!attackingYou.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(bool known, bool attackingYou)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.attackingYouKnown = known;
    f.attackingYou = attackingYou;
    return f;
}

bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ValidAttackingYouTest, Parses)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.attackingYou").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!attackingYou").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.YouDontCtrl+attackingYou").isSupported());
}

TEST(ValidAttackingYouTest, Matches)
{
    const ValidSelector s = ValidSelector::parse("Creature.attackingYou");
    EXPECT_EQ(s.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(s.matches(creature(true, false)), Match::No);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}

TEST(ValidAttackingYouTest, Negated)
{
    const ValidSelector s = ValidSelector::parse("Creature.!attackingYou");
    EXPECT_EQ(s.matches(creature(true, true)), Match::No);
    EXPECT_EQ(s.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}

TEST(ValidAttackingYouTest, AbilityUsingItIsSupported)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.attackingYou"));
}
