// Valid selector property ChosenCard: Valid selector property ChosenCard
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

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

namespace
{
CardFacts bear(bool known, bool chosen)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.chosenCardKnown = known;
    f.isChosenCard = chosen;
    return f;
}
} // namespace

TEST(ValidChosenCardTest, Supported)
{
    EXPECT_TRUE(ValidSelector::parse("Card.ChosenCard").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!ChosenCard").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.YouCtrl+ChosenCard").isSupported());
}

TEST(ValidChosenCardTest, Matches)
{
    const ValidSelector s = ValidSelector::parse("Card.ChosenCard");
    EXPECT_EQ(s.matches(bear(true, true)), Match::Yes);
    EXPECT_EQ(s.matches(bear(true, false)), Match::No);
    EXPECT_EQ(s.matches(bear(false, false)), Match::Unknown);
}

TEST(ValidChosenCardTest, Negated)
{
    const ValidSelector s = ValidSelector::parse("Card.!ChosenCard");
    EXPECT_EQ(s.matches(bear(true, true)), Match::No);
    EXPECT_EQ(s.matches(bear(true, false)), Match::Yes);
    EXPECT_EQ(s.matches(bear(false, false)), Match::Unknown);
}
