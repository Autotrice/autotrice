// Cost lines below are `Cost$` / `ManaCost:` values as they appear in Forge scripts; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>

using namespace rules;

TEST(ManaCostParse, GenericAndColoured)
{
    const ManaCost c = ManaCost::parse("2 W W");
    EXPECT_TRUE(c.valid);
    EXPECT_EQ(c.genericAmount(), 2);
    EXPECT_EQ(c.coloredCount('W'), 2);
    EXPECT_EQ(c.manaValue(), 4);
    EXPECT_EQ(c.shards.size(), 3);
}

TEST(ManaCostParse, EmptyAndNoCost)
{
    EXPECT_TRUE(ManaCost::parse("").isEmpty());
    EXPECT_FALSE(ManaCost::parse("").noCost);
    const ManaCost none = ManaCost::parse("no cost");
    EXPECT_TRUE(none.noCost);
    EXPECT_TRUE(none.valid);
    EXPECT_EQ(ManaCost::parse("0").manaValue(), 0);
    EXPECT_EQ(ManaCost::parse("10").genericAmount(), 10);
}

TEST(ManaCostParse, ShardKinds)
{
    ManaShard s;
    ASSERT_TRUE(ManaShard::parse("WU", s));
    EXPECT_EQ(s.kind, ManaShard::Hybrid);
    EXPECT_EQ(s.colors, "WU");
    ASSERT_TRUE(ManaShard::parse("2W", s));
    EXPECT_EQ(s.kind, ManaShard::TwoBrid);
    EXPECT_EQ(s.generic, 2);
    ASSERT_TRUE(ManaShard::parse("2/G", s));
    EXPECT_EQ(s.kind, ManaShard::TwoBrid);
    EXPECT_EQ(s.colors, "G");
    ASSERT_TRUE(ManaShard::parse("BP", s));
    EXPECT_EQ(s.kind, ManaShard::Phyrexian);
    ASSERT_TRUE(ManaShard::parse("RWP", s));
    EXPECT_EQ(s.kind, ManaShard::Phyrexian);
    EXPECT_EQ(s.colors, "RW");
    ASSERT_TRUE(ManaShard::parse("C", s));
    EXPECT_EQ(s.kind, ManaShard::Colorless);
    ASSERT_TRUE(ManaShard::parse("S", s));
    EXPECT_EQ(s.kind, ManaShard::Snow);
    ASSERT_TRUE(ManaShard::parse("X", s));
    EXPECT_EQ(s.kind, ManaShard::X);
    ASSERT_TRUE(ManaShard::parse("CW", s));
    EXPECT_EQ(s.kind, ManaShard::Hybrid);
    for (const char *bad : {"", "T", "Sac<1/CARDNAME>", "Q", "-1", "Mandatory"}) {
        EXPECT_FALSE(ManaShard::parse(bad, s)) << bad;
    }
}

TEST(ManaCostParse, XCostAndInvalidTokens)
{
    const ManaCost x = ManaCost::parse("X X R");
    EXPECT_EQ(x.xCount(), 2);
    EXPECT_EQ(x.manaValue(), 1);
    const ManaCost bad = ManaCost::parse("2 Mandatory");
    EXPECT_FALSE(bad.valid);
    EXPECT_EQ(bad.invalidTokens, QStringList{"Mandatory"});
}

TEST(CostParse, TapOnly)
{
    const Cost c = Cost::parse("T");
    EXPECT_TRUE(c.tap);
    EXPECT_TRUE(c.mana.isEmpty());
    EXPECT_TRUE(c.parts.isEmpty());
    EXPECT_TRUE(c.isSupported());
}

TEST(CostParse, ManaAndTap)
{
    const Cost c = Cost::parse("3 B B T");
    EXPECT_TRUE(c.tap);
    EXPECT_EQ(c.mana.genericAmount(), 3);
    EXPECT_EQ(c.mana.coloredCount('B'), 2);
    EXPECT_TRUE(c.isSupported());
}

TEST(CostParse, PayLife)
{
    const Cost c = Cost::parse("T PayLife<2>");
    ASSERT_EQ(c.parts.size(), 1);
    EXPECT_EQ(c.parts[0].kind, "PayLife");
    EXPECT_EQ(c.parts[0].amount, 2);
    EXPECT_TRUE(c.isSupported());
    EXPECT_EQ(Cost::parse("PayLife<X>").unsupportedReasons(), QStringList{"cost:PayLife"});
}

TEST(CostParse, SacrificeSelfAndChoice)
{
    const Cost self = Cost::parse("W Sac<1/CARDNAME>");
    ASSERT_NE(self.part("Sac"), nullptr);
    EXPECT_TRUE(self.part("Sac")->targetsSelf());
    EXPECT_EQ(self.unsupportedReasons(), QStringList{"cost:Sac"});

    // Descriptions contain spaces and slashes; they stay inside one part.
    const Cost choice = Cost::parse("T Sac<1/Creature.Other;Artifact.Other/another creature or artifact>");
    ASSERT_EQ(choice.parts.size(), 1);
    EXPECT_EQ(choice.parts[0].selector, "Creature.Other;Artifact.Other");
    EXPECT_EQ(choice.parts[0].description, "another creature or artifact");
    const Cost tapType = Cost::parse("tapXType<2/Artifact;Creature/artifacts and/or creatures>");
    ASSERT_EQ(tapType.parts.size(), 1);
    EXPECT_EQ(tapType.parts[0].kind, "tapXType");
    EXPECT_EQ(tapType.parts[0].description, "artifacts and/or creatures");
}

TEST(CostParse, CounterAndXParts)
{
    const Cost c = Cost::parse("SubCounter<1/LOYALTY>");
    EXPECT_EQ(c.parts[0].selector, "LOYALTY");
    // A loyalty part is paid by CostPayer, so it is no reason; other counters still are.
    EXPECT_TRUE(c.unsupportedReasons().isEmpty());
    EXPECT_EQ(c.loyaltyDelta().value_or(99), -1);
    EXPECT_EQ(Cost::parse("AddCounter<0/LOYALTY>").loyaltyDelta().value_or(99), 0);
    EXPECT_EQ(Cost::parse("AddCounter<2/LOYALTY>").loyaltyDelta().value_or(99), 2);
    EXPECT_FALSE(Cost::parse("SubCounter<X/LOYALTY>").loyaltyDelta().has_value());
    EXPECT_EQ(Cost::parse("SubCounter<1/P1P1>").unsupportedReasons(), QStringList{"cost:SubCounter"});
    const Cost d = Cost::parse("3 B B T Sac<X/Creature.Other/other creature(s)>");
    EXPECT_TRUE(d.parts[0].amountIsX);
    EXPECT_EQ(Cost::parse("X 1 R").unsupportedReasons(), QStringList{"cost:X"});
}

TEST(CostParse, UnsupportedMarkers)
{
    EXPECT_EQ(Cost::parse("Q").unsupportedReasons(), QStringList{"cost:Q"});
    // Snow, Phyrexian and twobrid shards are payable: no longer unsupported.
    EXPECT_TRUE(Cost::parse("2 S").unsupportedReasons().isEmpty());
    EXPECT_TRUE(Cost::parse("1 BP").unsupportedReasons().isEmpty());
    EXPECT_TRUE(Cost::parse("2W 2W").unsupportedReasons().isEmpty());
    const Cost mandatory = Cost::parse("Mandatory");
    EXPECT_EQ(mandatory.unknownTokens, QStringList{"Mandatory"});
    EXPECT_EQ(mandatory.unsupportedReasons(), QStringList{"cost:unknown"});
    EXPECT_TRUE(Cost::parse("W U").isSupported());
    EXPECT_TRUE(Cost::parse("WU 1").isSupported());
    EXPECT_TRUE(Cost::parse("").empty);
}

TEST(CostForSpell, SpellCostOrManaCost)
{
    const CardScript script = CardScript::parse("Name:Test Spell\n"
                                                "ManaCost:2 U\n"
                                                "Types:Instant\n"
                                                "A:SP$ Draw | NumCards$ 1\n");
    ASSERT_EQ(script.faces.size(), 1);
    const CardFace &face = script.faces[0];
    const Cost fromFace = Cost::forSpell(face, face.abilities[0]);
    EXPECT_EQ(fromFace.mana.manaValue(), 3);

    const Cost fromCost = Cost::forSpell(face, ScriptAbility::parse("SP$ Draw | Cost$ 1 PayLife<2>"));
    EXPECT_EQ(fromCost.mana.manaValue(), 1);
    ASSERT_EQ(fromCost.parts.size(), 1);

    const Cost noCost = Cost::forSpell(CardScript::parse("Name:Free\nManaCost:no cost\n").faces[0],
                                       ScriptAbility::parse("SP$ Draw"));
    EXPECT_TRUE(noCost.mana.noCost);
}

TEST(CostParse, AbilityLine)
{
    const ScriptAbility ab =
        ScriptAbility::parse("AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.");
    const Cost c = Cost::parse(ab.param("Cost"));
    EXPECT_TRUE(c.tap);
    EXPECT_TRUE(c.isSupported());
}
