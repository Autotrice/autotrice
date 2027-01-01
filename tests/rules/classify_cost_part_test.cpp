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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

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

// CR 701.20a: nothing here shows the hand to the opponents, so `Reveal<1/Hand>` is not paid by the server on any cost
// path: the cost stays manual rather than being waved through as a no-op.
TEST(ClassifyCostPart, RevealHandStaysManualOnEveryCostPath)
{
    EXPECT_FALSE(altWith("Reveal<1/Hand>").isSupported());
    EXPECT_FALSE(Cost::parse(QStringLiteral("T Reveal<1/Hand>")).isSupported());
    EXPECT_FALSE(Cost::parse(QStringLiteral("2 Reveal<1/Hand>")).unsupportedReasons().isEmpty());
    EXPECT_FALSE(Cost::parse(QStringLiteral("Reveal<2/SameColor>")).isSupported());
    const QMap<QString, QString> svars;
    EXPECT_FALSE(
        UnlessSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Draw | UnlessCost$ Reveal<1/Hand>")), &svars)
            .isSupported());
}

namespace
{
QStringList sacrificedReasons(const char *cost)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n"
                                        "A:AB$ DealDamage | Cost$ ") +
                         QString::fromLatin1(cost) +
                         QStringLiteral(" | NumDmg$ Y | Defined$ Player.Opponent | SubAbility$ DBExile\n"
                                        "SVar:X:Count$xPaid\nSVar:Y:Sacrificed$CardPower\n"
                                        "SVar:DBExile:DB$ ChangeZone | Defined$ SacrificedCards | Origin$ Graveyard | "
                                        "Destination$ Exile\n");
    QStringList out;
    for (const AbilitySupport &a : checkSupport(CardScript::parse(text).faces[0]).abilities) {
        out.append(a.reasons);
    }
    return out;
}
} // namespace

// CR 201.5c: the short name is the source like CARDNAME is, in the sacrifice-with-self check too.
TEST(ClassifyCostPart, SacrificeOfTheShortNameRecordsTheSacrificedCardLikeCardname)
{
    EXPECT_TRUE(sacrificedReasons("Sac<1/CARDNAME> Sac<X/Creature.Other/creature>").isEmpty());
    EXPECT_TRUE(sacrificedReasons("Sac<1/NICKNAME> Sac<X/Creature.Other/creature>").isEmpty());
}

// Support and the server count the same parts as picks: a Sac next to a GainLife pick is two picks on both sides.
TEST(ClassifyCostPart, SupportCountsGainLifeAsAPickLikeTheServer)
{
    EXPECT_TRUE(sacrificedReasons("Sac<1/Creature>").isEmpty());
    EXPECT_FALSE(sacrificedReasons("Sac<1/Creature> GainLife<2/Player.Opponent>").isEmpty());
    EXPECT_TRUE(isPickCostKind(CostPartKind::GainLife));
    EXPECT_TRUE(isPickCostKind(CostPartKind::Exile));
    EXPECT_FALSE(isPickCostKind(CostPartKind::RevealHand));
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
