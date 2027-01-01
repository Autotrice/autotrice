/** @file classify_cost_part_test.cpp
 *  @brief rules::classifyCostPart: the one place a cost part's kind word gets its meaning, and the callers that read it
 *         (alternative costs, ability costs, extra costs, mana abilities). Scripts are made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
CostPart partOf(const char *text)
{
    const Cost cost = Cost::parse(QString::fromLatin1(text));
    EXPECT_EQ(cost.parts.size(), 1) << text;
    return cost.parts.isEmpty() ? CostPart{} : cost.parts.first();
}

AlternativeCostStatic altWith(const char *cost)
{
    return AlternativeCostStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ ") +
                             QString::fromLatin1(cost)),
        {});
}
} // namespace

TEST(ClassifyCostPart, ReturnsKindAndParameters)
{
    const ClassifiedCostPart sac = classifyCostPart(partOf("Sac<2/Creature.Other>"));
    EXPECT_EQ(sac.kind, CostPartKind::Sacrifice);
    EXPECT_TRUE(sac.amountLiteral);
    EXPECT_EQ(sac.amount, 2);
    EXPECT_EQ(sac.selector, QStringLiteral("Creature.Other"));
    EXPECT_FALSE(sac.refersToSource);

    EXPECT_EQ(classifyCostPart(partOf("tapXType<X/Creature>")).kind, CostPartKind::TapType);
    EXPECT_TRUE(classifyCostPart(partOf("tapXType<X/Creature>")).amountIsX);
    EXPECT_EQ(classifyCostPart(partOf("Reveal<1/Hand>")).kind, CostPartKind::RevealHand);
    EXPECT_EQ(classifyCostPart(partOf("Reveal<1/Creature>")).kind, CostPartKind::Reveal);
    EXPECT_EQ(classifyCostPart(partOf("Unattach<Equipment.Attached/text>")).selector,
              QStringLiteral("Equipment.Attached"));
    EXPECT_TRUE(classifyCostPart(partOf("Unattach<OriginalHost/text>")).originalHost);
    EXPECT_TRUE(classifyCostPart(partOf("Discard<0/Hand>")).wholeHand);
    EXPECT_TRUE(classifyCostPart(partOf("Discard<1/Random>")).random);
    EXPECT_EQ(classifyCostPart(partOf("Draw<1>")).kind, CostPartKind::Other);
}

// CR 201.4: a card's short name refers to the card as its full name does, so both name the source.
TEST(ClassifyCostPart, NicknameNamesTheSourceLikeCardname)
{
    EXPECT_TRUE(classifyCostPart(partOf("Sac<1/CARDNAME>")).refersToSource);
    EXPECT_TRUE(classifyCostPart(partOf("Sac<1/NICKNAME>")).refersToSource);
    EXPECT_TRUE(partOf("Sac<1/NICKNAME>").targetsSelf());

    AltCostPick pick;
    QStringList why;
    ASSERT_TRUE(AltCostPick::fromAbilityCostPart(partOf("Sac<1/NICKNAME>"), pick, why));
    EXPECT_TRUE(pick.self);

    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/NICKNAME> | Produced$ G | Amount$ 2 | "
        "SpellDescription$ Add GG.\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const QList<ManaAbility> abilities = manaAbilities(script.faces.first());
    ASSERT_FALSE(abilities.isEmpty());
    EXPECT_TRUE(abilities.first().isSupported()) << abilities.first().unsupported.join(',').toStdString();
}

// CR 118.1 and 601.2f: a cost is any action or payment, so showing cards from hand is as legal an alternative cost as
// it is an ability cost. The kinds are one shared reading, so the alternative cost reads the typed ones too.
TEST(ClassifyCostPart, AlternativeCostReadsTypedRevealAndBehold)
{
    for (const char *cost : {"Reveal<1/Creature.Blue>", "Behold<1/Elf>"}) {
        const AlternativeCostStatic parsed = altWith(cost);
        ASSERT_TRUE(parsed.isSupported()) << cost << ' ' << parsed.reasons.join(',').toStdString();
        ASSERT_EQ(parsed.picks.size(), 1) << cost;
        EXPECT_EQ(parsed.picks.first().count, 1);
    }
    EXPECT_EQ(altWith("Reveal<1/Creature.Blue>").picks.first().kind, AltCostPick::Reveal);
    EXPECT_EQ(altWith("Behold<1/Elf>").picks.first().kind, AltCostPick::Behold);
}

// SHOULD DIFFER: a spell being cast is not a permanent with anything attached, so Unattach is no alternative cost.
TEST(ClassifyCostPart, AlternativeCostRefusesUnattach)
{
    EXPECT_FALSE(altWith("Unattach<Equipment.Attached/text>").isSupported());
    AltCostPick pick;
    QStringList why;
    EXPECT_TRUE(AltCostPick::fromAbilityCostPart(partOf("Unattach<Equipment.Attached/text>"), pick, why));
}

// CR 118.3: showing your hand needs no resources and no choice, so every cost path accepts it and it pays nothing.
TEST(ClassifyCostPart, RevealHandIsAcceptedEverywhere)
{
    EXPECT_TRUE(altWith("Reveal<1/Hand>").isSupported());
    EXPECT_TRUE(Cost::parse(QStringLiteral("T Reveal<1/Hand>")).isSupported());
    EXPECT_TRUE(Cost::parse(QStringLiteral("2 Reveal<1/Hand>")).unsupportedReasons().isEmpty());
    // Two cards that share a colour is a choice the server does not read.
    EXPECT_FALSE(Cost::parse(QStringLiteral("Reveal<2/SameColor>")).isSupported());
}

// CR 118.1: an opponent gaining life is a legal payment wherever a cost is; one reading serves both paths.
TEST(ClassifyCostPart, GainLifeIsAPickForAbilityCostsToo)
{
    AltCostPick pick;
    QStringList why;
    ASSERT_TRUE(AltCostPick::fromAbilityCostPart(partOf("GainLife<3/Player.Opponent>"), pick, why));
    EXPECT_EQ(pick.kind, AltCostPick::OpponentGainsLife);
    EXPECT_EQ(pick.count, 3);
    const AlternativeCostStatic alt = altWith("GainLife<3/Player.Opponent>");
    ASSERT_EQ(alt.picks.size(), 1);
    EXPECT_EQ(alt.picks.first().kind, AltCostPick::OpponentGainsLife);
}
