// The numeric shapes of Valid$ selectors that compare a card's numbers:
// parity (cmcEven/cmcOdd, powerEven/powerOdd, toughnessEven/toughnessOdd), modulo (cmcM20/cmcM21),
// totalPT_ comparisons, equalPT, power/toughness against the base P/T, card-type counts, a counter
// test whose amount is an SVar, and the ManaSpent comparison.
// Facts are built by hand; no cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.powerKnown = true;
    f.power = 2;
    f.toughness = 2;
    return f;
}

Match match(const char *form, const CardFacts &facts, bool allowX = false)
{
    return ValidSelector::parse(form, {.allowX = allowX, .allowY = true, .allowNamedVar = true}).matches(facts);
}

bool supported(const char *form, bool allowX = false)
{
    return ValidSelector::parse(form, {.allowX = allowX, .allowY = true, .allowNamedVar = true}).isSupported();
}
} // namespace

TEST(T5SelNumericVarB, SupportedForms)
{
    for (const char *form : {"Creature.cmcEven",          "Creature.cmcOdd",
                             "Creature.powerEven",        "Creature.powerOdd",
                             "Creature.toughnessEven",    "Creature.toughnessOdd",
                             "Creature.cmcM20",           "Creature.cmcM21",
                             "Creature.totalPT_LE5",      "Creature.totalPTGE5",
                             "Creature.equalPT",          "Creature.!equalPT",
                             "Creature.powerGTbasePower", "Creature.powerNOTbasePower",
                             "Creature.powerEQbasePower", "Creature.toughnessNOTbaseToughness",
                             "Creature.powerGTtoughness", "Creature.numTypesGE2",
                             "Card.numTypesEQ1",          "Creature.counters_GE1_P1P1",
                             "Creature.counters_GE_M1M1", "Card.ManaSpent EQ0"}) {
        const ValidSelector s = ValidSelector::parse(form, {.allowY = true, .allowNamedVar = true});
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
    for (const char *form : {"Creature.counters_GEX_CHARGE", "Creature.counters_LTX_P1P1", "Creature.totalPT_EQX"}) {
        EXPECT_TRUE(supported(form, true)) << form;
        EXPECT_FALSE(supported(form)) << form;
    }
    for (const char *form : {"Creature.cmcBogus", "Creature.counters_ZZ1_P1P1"}) {
        EXPECT_FALSE(supported(form)) << form;
    }
}

TEST(T5SelNumericVarB, CmcParity)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.cmcEven", f), Match::Unknown);
    f.cmcKnown = true;
    f.cmc = 4;
    EXPECT_EQ(match("Creature.cmcEven", f), Match::Yes);
    EXPECT_EQ(match("Creature.cmcOdd", f), Match::No);
    f.cmc = 3;
    EXPECT_EQ(match("Creature.cmcEven", f), Match::No);
    EXPECT_EQ(match("Creature.cmcOdd", f), Match::Yes);
    f.cmc = 0; // zero is even
    EXPECT_EQ(match("Creature.cmcEven", f), Match::Yes);
}

TEST(T5SelNumericVarB, PowerAndToughnessParity)
{
    CardFacts f = creature();
    f.power = 3;
    f.toughness = 4;
    EXPECT_EQ(match("Creature.powerOdd", f), Match::Yes);
    EXPECT_EQ(match("Creature.powerEven", f), Match::No);
    EXPECT_EQ(match("Creature.toughnessEven", f), Match::Yes);
    EXPECT_EQ(match("Creature.toughnessOdd", f), Match::No);
    f.powerKnown = false;
    EXPECT_EQ(match("Creature.powerOdd", f), Match::Unknown);
}

TEST(T5SelNumericVarB, CmcModulo)
{
    CardFacts f = creature();
    f.cmcKnown = true;
    f.cmc = 4;
    EXPECT_EQ(match("Creature.cmcM20", f), Match::Yes);
    EXPECT_EQ(match("Creature.cmcM21", f), Match::No);
    f.cmc = 7;
    EXPECT_EQ(match("Creature.cmcM20", f), Match::No);
    EXPECT_EQ(match("Creature.cmcM21", f), Match::Yes);
    f.cmcKnown = false;
    EXPECT_EQ(match("Creature.cmcM20", f), Match::Unknown);
}

TEST(T5SelNumericVarB, TotalPowerAndToughness)
{
    CardFacts f = creature();
    f.power = 2;
    f.toughness = 3;
    EXPECT_EQ(match("Creature.totalPT_LE5", f), Match::Yes);
    EXPECT_EQ(match("Creature.totalPT_LE4", f), Match::No);
    EXPECT_EQ(match("Creature.totalPTGE5", f), Match::Yes);
    EXPECT_EQ(match("Creature.totalPT_GE9", f), Match::No);
    EXPECT_EQ(match("Creature.totalPT_LE8", f), Match::Yes);
    f.xValue = 5;
    EXPECT_EQ(match("Creature.totalPT_EQX", f, true), Match::Yes);
    f.powerKnown = false;
    EXPECT_EQ(match("Creature.totalPT_LE5", f), Match::Unknown);
}

TEST(T5SelNumericVarB, EqualPowerAndToughness)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.equalPT", f), Match::Yes);
    EXPECT_EQ(match("Creature.!equalPT", f), Match::No);
    f.toughness = 3;
    EXPECT_EQ(match("Creature.equalPT", f), Match::No);
    EXPECT_EQ(match("Creature.!equalPT", f), Match::Yes);
    f.powerKnown = false;
    EXPECT_EQ(match("Creature.equalPT", f), Match::Unknown);
}

TEST(T5SelNumericVarB, PowerAgainstBasePower)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.powerGTbasePower", f), Match::Unknown);
    f.basePowerKnown = true;
    f.power = 3;
    f.basePower = 1;
    EXPECT_EQ(match("Creature.powerGTbasePower", f), Match::Yes);
    EXPECT_EQ(match("Creature.powerNOTbasePower", f), Match::Yes);
    EXPECT_EQ(match("Creature.powerEQbasePower", f), Match::No);
    f.basePower = 3;
    EXPECT_EQ(match("Creature.powerGTbasePower", f), Match::No);
    EXPECT_EQ(match("Creature.powerNOTbasePower", f), Match::No);
    EXPECT_EQ(match("Creature.powerEQbasePower", f), Match::Yes);
}

TEST(T5SelNumericVarB, PowerAgainstToughness)
{
    CardFacts f = creature();
    f.power = 4;
    f.toughness = 2;
    EXPECT_EQ(match("Creature.powerGTtoughness", f), Match::Yes);
    f.toughness = 4;
    EXPECT_EQ(match("Creature.powerGTtoughness", f), Match::No);
}

TEST(T5SelNumericVarB, NumTypesCountsCardTypes)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.numTypesGE2", f), Match::No);
    f.types = {QStringLiteral("Legendary"), QStringLiteral("Creature")}; // a supertype is not a card type
    EXPECT_EQ(match("Creature.numTypesGE2", f), Match::No);
    f.types.append(QStringLiteral("Artifact"));
    EXPECT_EQ(match("Creature.numTypesGE2", f), Match::Yes);
    f.typesKnown = false;
    EXPECT_EQ(match("Creature.numTypesGE2", f), Match::Unknown);
}

TEST(T5SelNumericVarB, CounterAmountsReadAnSVar)
{
    CardFacts f = creature();
    f.countersKnown = true;
    f.counters[QStringLiteral("P1P1")] = 2;
    EXPECT_EQ(match("Creature.counters_LTX_P1P1", f, true), Match::Unknown); // X not bound
    f.xValue = 2;
    EXPECT_EQ(match("Creature.counters_LTX_P1P1", f, true), Match::No);
    EXPECT_EQ(match("Creature.counters_LEX_P1P1", f, true), Match::Yes);
    f.xValue = 3;
    EXPECT_EQ(match("Creature.counters_LTX_P1P1", f, true), Match::Yes);
    f.counters[QStringLiteral("CHARGE")] = 20;
    f.xValue = 20;
    EXPECT_EQ(match("Creature.counters_GEX_CHARGE", f, true), Match::Yes);
}

TEST(T5SelNumericVarB, CounterWithoutAnAmountMeansOne)
{
    CardFacts f = creature();
    f.countersKnown = true;
    f.counters[QStringLiteral("M1M1")] = 0;
    EXPECT_EQ(match("Creature.counters_GE_M1M1", f), Match::No);
    f.counters[QStringLiteral("M1M1")] = 1;
    EXPECT_EQ(match("Creature.counters_GE_M1M1", f), Match::Yes);
}

TEST(T5SelNumericVarB, ManaSpentComparesThePayment)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.ManaSpent EQ0", f), Match::Unknown); // no payment recorded
    f.mutableCold().manaSpent = {0, 0, 0, 0, 0};
    EXPECT_EQ(match("Card.ManaSpent EQ0", f), Match::Yes);
    f.mutableCold().manaSpent = {1, 0, 0, 0, 0};
    EXPECT_EQ(match("Card.ManaSpent EQ0", f), Match::No);
    EXPECT_EQ(match("Card.ManaSpent GE1", f), Match::Yes);
}
