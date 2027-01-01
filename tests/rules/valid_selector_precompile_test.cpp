#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>
#include <set>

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

namespace
{
std::shared_ptr<CardFacts> shared(CardFacts f)
{
    return std::make_shared<CardFacts>(std::move(f));
}

/// A spread of cards: facts with every nested reader answered, facts with none answered, and in-between ones, so
/// Yes, No and Unknown all show up on the nested paths.
QList<CardFacts> cardSpread()
{
    QList<CardFacts> out;
    for (const int power : {1, 4}) {
        for (const bool answered : {false, true}) {
            CardFacts c = creature(power, power + 1);
            c.name = QStringLiteral("Grizzly Bears");
            c.toughness = power;
            if (answered) {
                c.stackTargetsKnown = true;
                c.targetCardFacts = {shared(creature(power, 1))};
                c.attachedKnown = true;
                c.attached = true;
                c.attachedToFacts = shared(creature(power, 1));
                c.attachedCardsKnown = true;
                c.attachedCardFacts = {shared(creature(power, 3))};
                c.damagedByKnown = true;
                c.damagedBySources = {shared(creature(power, 1))};
                c.controllerDamagersKnown = true;
                c.controllerDamagers = {creature(power, 1), creature(power + 1, 1)};
                c.sourceChosenKnown = true;
                c.sourceChosenType = QStringLiteral("Elf");
                c.nameKnown = true;
            }
            out.append(c);
        }
    }
    CardFacts other = creature(2, 2);
    other.name = QStringLiteral("Llanowar Elves");
    other.nameKnown = true;
    other.attachedKnown = true; // attached to nothing
    out.append(other);
    return out;
}
} // namespace

// The precompiled path (nested selectors parsed once with the outer selector) must answer exactly as the path that
// parses each nested selector's text on every match.
TEST(ValidSelectorPrecompile, PrecompiledPathMatchesTheUnprecompiledPath)
{
    const char *texts[] = {
        "Card.IsTargeting Creature.powerGE3",
        "Card.!IsTargeting Creature.powerGE3",
        "Creature.AttachedTo Creature.powerGE3",
        "Creature.!AttachedTo Creature.powerGE3",
        "Creature.EnchantedBy Aura.cmcGE2",
        "Creature.!EnchantedBy Aura.cmcGE2",
        "Creature.DamagedBy Creature.powerGE3",
        "Creature.!DamagedBy Creature.powerGE3",
        "Creature.ControlledBy Player.wasDealtCombatDamageThisTurnBy Creature.powerGE2 GE2",
        "Creature.!ControlledBy Player.wasDealtCombatDamageThisTurnBy Creature.powerGE2 GE1",
        "Creature.toughnessGE2",
        "Creature.powerLEX",
        "Creature.cmcLEY",
        "Creature.ChosenType",
        "Creature.IsNotChosenType",
        "Creature.namedGrizzly Bears",
        "Creature.!namedGrizzly Bears",
    };
    const QList<CardFacts> cards = cardSpread();
    std::set<Match> seen;
    for (const char *text : texts) {
        ValidSelector pre = ValidSelector::parse(QString::fromLatin1(text),
                                                 {.allowX = true, .allowY = true, .allowNamedVar = true});
        ASSERT_TRUE(pre.isSupported()) << text;
        ValidSelector plain = pre.withoutPrecompiledNested();
        pre.bindX(3);
        plain.bindX(3);
        for (const CardFacts &card : cards) {
            const Match expected = plain.matches(card);
            seen.insert(expected);
            EXPECT_EQ(pre.matches(card), expected) << text;
            EXPECT_EQ(pre.matches(card), expected) << text << " (asked again)";
        }
    }
    EXPECT_TRUE(seen.count(Match::Yes) && seen.count(Match::No) && seen.count(Match::Unknown));
}
