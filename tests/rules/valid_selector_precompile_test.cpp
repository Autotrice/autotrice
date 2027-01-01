#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>

using namespace rules;

// ValidSelector parses the selectors nested inside its properties (`DamagedBy <sel>`, `EnchantedBy <sel>`) once, when
// the outer selector is parsed. These tests pin that a parsed selector answers like the text says, for a mix of
// property kinds, and that one parsed selector answers the same on every card it is asked about.
namespace
{
CardFacts creature(int power, int cmc)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.powerKnown = true;
    f.power = power;
    f.toughness = 2;
    f.cmcKnown = true;
    f.cmc = cmc;
    f.keywordsKnown = true;
    f.tokenKnown = true;
    return f;
}
} // namespace

TEST(ValidSelectorPrecompile, PropertyMixAnswersLikeTheText)
{
    CardFacts c = creature(3, 4);
    c.countersKnown = true;
    c.counters.insert(QStringLiteral("LORE"), 1);
    c.rememberedPlayerKnown = true;
    c.controlledByRememberedPlayer = true;

    const struct
    {
        const char *text;
        Match expected;
    } cases[] = {
        {"Creature.powerGE3+cmcLE4", Match::Yes},
        {"Creature.powerGE4", Match::No},
        {"Creature.cmcGE5,Creature.powerLE3", Match::Yes},
        {"Creature.HasCounters", Match::Yes},
        {"Creature.!HasCounters", Match::No},
        {"Creature.nonCreature", Match::No},
        {"Creature.!Dinosaur+powerGE1", Match::Yes},
        {"Creature.RememberedPlayerCtrl", Match::Yes},
    };
    for (const auto &k : cases) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(k.text));
        ASSERT_TRUE(s.isSupported()) << k.text;
        EXPECT_EQ(s.matches(c), k.expected) << k.text;
        EXPECT_EQ(s.matches(c), k.expected) << k.text; // asked again: same answer
    }
}

TEST(ValidSelectorPrecompile, NestedSelectorsAnswerForEveryCard)
{
    const ValidSelector enchanted = ValidSelector::parse("Creature.EnchantedBy Aura.cmcGE2");
    const ValidSelector damaged = ValidSelector::parse("Creature.DamagedBy Creature.powerGE3");
    ASSERT_TRUE(enchanted.isSupported());
    ASSERT_TRUE(damaged.isSupported());

    const auto aura = [](int cmc) {
        auto a = std::make_shared<CardFacts>();
        a->typesKnown = true;
        a->types = {"Enchantment", "Aura"};
        a->cmcKnown = true;
        a->cmc = cmc;
        return a;
    };
    CardFacts cheap = creature(1, 1);
    cheap.attachedCardsKnown = true;
    cheap.attachedCardFacts = {aura(1)};
    CardFacts dear = creature(1, 1);
    dear.attachedCardsKnown = true;
    dear.attachedCardFacts = {aura(3)};
    for (int round = 0; round < 3; ++round) {
        EXPECT_EQ(enchanted.matches(cheap), Match::No);
        EXPECT_EQ(enchanted.matches(dear), Match::Yes);
    }

    CardFacts hurt = creature(1, 1);
    hurt.damagedByKnown = true;
    hurt.damagedBySources = {std::make_shared<CardFacts>(creature(4, 1))};
    CardFacts scratched = creature(1, 1);
    scratched.damagedByKnown = true;
    scratched.damagedBySources = {std::make_shared<CardFacts>(creature(2, 1))};
    for (int round = 0; round < 3; ++round) {
        EXPECT_EQ(damaged.matches(hurt), Match::Yes);
        EXPECT_EQ(damaged.matches(scratched), Match::No);
    }
}
