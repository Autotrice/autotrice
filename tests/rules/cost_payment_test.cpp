// Cost lines below are made-up `Cost$` / `ManaCost:` values in Forge syntax; no card scripts are copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
Cost cost(const char *text)
{
    return Cost::parse(QString::fromLatin1(text));
}
ManaPool pool(int w, int u, int b, int r, int g, int c)
{
    ManaPool p;
    p.w = w;
    p.u = u;
    p.b = b;
    p.r = r;
    p.g = g;
    p.c = c;
    return p;
}
PaymentChoice pay(const ManaPool &spend, int life = 0)
{
    PaymentChoice choice;
    choice.spend = spend;
    choice.life = life;
    return choice;
}
} // namespace

TEST(ManaPoolTest, TotalAndLetters)
{
    const ManaPool p = pool(1, 2, 0, 0, 3, 1);
    EXPECT_EQ(p.total(), 7);
    EXPECT_EQ(p.toString(), "1W 2U 3G 1C");
    EXPECT_EQ(ManaPool().toString(), "0");
    EXPECT_EQ(ManaPool::indexOf('C'), 5);
    EXPECT_EQ(ManaPool::indexOf('X'), -1);
    EXPECT_EQ(ManaPool::letter(3), QChar('R'));
}

TEST(PlanPayment, ExactPoolIsForced)
{
    const PaymentPlan plan = planPayment(cost("2 W U"), pool(2, 1, 0, 0, 1, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.spend, pool(2, 1, 0, 0, 1, 0));
    EXPECT_EQ(plan.payment.life, 0);
    EXPECT_FALSE(plan.needsTap);
    EXPECT_TRUE(plan.reasons.isEmpty());
}

TEST(PlanPayment, OneColourOnlyIsForced)
{
    const PaymentPlan plan = planPayment(cost("3 G"), pool(0, 0, 0, 0, 6, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.spend, pool(0, 0, 0, 0, 4, 0));

    // The coloured shard is fixed; only blue is left for the generic part.
    const PaymentPlan mixed = planPayment(cost("2 W"), pool(1, 5, 0, 0, 0, 0), 0);
    ASSERT_EQ(mixed.status, PaymentPlan::Forced);
    EXPECT_EQ(mixed.payment.spend, pool(1, 2, 0, 0, 0, 0));

    // No mana at all costs nothing.
    EXPECT_EQ(planPayment(cost("T"), ManaPool(), 0).status, PaymentPlan::Forced);
}

TEST(PlanPayment, TwoWaysNeedsChoice)
{
    const PaymentPlan plan = planPayment(cost("1 W"), pool(1, 1, 0, 1, 0, 0), 0);
    EXPECT_EQ(plan.status, PaymentPlan::NeedsChoice);
    EXPECT_TRUE(plan.payment.spend.isEmpty());
    EXPECT_TRUE(plan.reasons.isEmpty());

    // Spare white could pay the generic part too.
    EXPECT_EQ(planPayment(cost("1 W"), pool(2, 1, 0, 0, 0, 0), 0).status, PaymentPlan::NeedsChoice);
}

TEST(PlanPayment, ShortfallIsCounted)
{
    const PaymentPlan plan = planPayment(cost("3 W W"), pool(1, 1, 0, 0, 0, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Insufficient);
    EXPECT_EQ(plan.shortfall, 3); // one W and two generic missing
    EXPECT_TRUE(plan.reasons.contains("short:W"));
    EXPECT_TRUE(plan.reasons.contains("short:generic"));
    EXPECT_TRUE(plan.payment.spend.isEmpty());

    // C shards want colourless mana; generic mana does not stand in.
    const PaymentPlan colorless = planPayment(cost("C"), pool(0, 0, 0, 0, 3, 0), 0);
    ASSERT_EQ(colorless.status, PaymentPlan::Insufficient);
    EXPECT_EQ(colorless.shortfall, 1);
    EXPECT_EQ(colorless.reasons, QStringList{"short:C"});

    // Hand-edited negative counters count as empty.
    EXPECT_EQ(planPayment(cost("1"), pool(-2, 0, 0, 0, 0, 0), 0).shortfall, 1);
}

TEST(PlanPayment, ColorlessShardsAndGeneric)
{
    const PaymentPlan plan = planPayment(cost("1 C"), pool(0, 0, 0, 0, 0, 2), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.spend, pool(0, 0, 0, 0, 0, 2));
}

TEST(PlanPayment, HybridWithOneColourAvailable)
{
    const PaymentPlan plan = planPayment(cost("1 WU"), pool(0, 2, 0, 0, 0, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.spend, pool(0, 2, 0, 0, 0, 0));

    // One of each, total equal to the cost: either side of the hybrid spends the same mana.
    const PaymentPlan both = planPayment(cost("1 WU"), pool(1, 1, 0, 0, 0, 0), 0);
    ASSERT_EQ(both.status, PaymentPlan::Forced);
    EXPECT_EQ(both.payment.spend, pool(1, 1, 0, 0, 0, 0));

    // Both colours and room to spare: the caster picks.
    EXPECT_EQ(planPayment(cost("WU"), pool(1, 1, 0, 0, 0, 0), 0).status, PaymentPlan::NeedsChoice);

    // Neither colour: short of the hybrid shard.
    const PaymentPlan none = planPayment(cost("WU"), pool(0, 0, 0, 0, 3, 0), 0);
    ASSERT_EQ(none.status, PaymentPlan::Insufficient);
    EXPECT_EQ(none.shortfall, 1);
}

TEST(PlanPayment, CommanderTaxIsGeneric)
{
    const PaymentPlan two = planPayment(cost("1 G"), pool(0, 0, 0, 0, 4, 0), 2);
    ASSERT_EQ(two.status, PaymentPlan::Forced);
    EXPECT_EQ(two.payment.spend, pool(0, 0, 0, 0, 4, 0));
    EXPECT_EQ(two.effectiveCost.mana.genericAmount(), 3);
    EXPECT_EQ(two.effectiveCost.mana.manaValue(), 4);

    const PaymentPlan four = planPayment(cost("1 G"), pool(0, 0, 0, 0, 4, 0), 4);
    ASSERT_EQ(four.status, PaymentPlan::Insufficient);
    EXPECT_EQ(four.effectiveCost.mana.genericAmount(), 5);
    EXPECT_EQ(four.shortfall, 2);

    // The caller's cost is not changed.
    const Cost base = cost("1 G");
    planPayment(base, ManaPool(), 4);
    EXPECT_EQ(base.mana.genericAmount(), 1);
}

TEST(PlanPayment, TapSetsNeedsTap)
{
    const PaymentPlan plan = planPayment(cost("T"), ManaPool(), 0);
    EXPECT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_TRUE(plan.needsTap);
    EXPECT_TRUE(planPayment(cost("1 T"), pool(0, 0, 0, 0, 0, 1), 0).needsTap);
    EXPECT_FALSE(planPayment(cost("1"), pool(0, 0, 0, 0, 0, 1), 0).needsTap);
}

TEST(PlanPayment, PayLifeSetsLife)
{
    const PaymentPlan plan = planPayment(cost("PayLife<2>"), ManaPool(), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.life, 2);

    // Life is not a choice, so it is filled in even when the mana needs one.
    const PaymentPlan choice = planPayment(cost("1 PayLife<2>"), pool(1, 1, 0, 0, 0, 0), 0);
    EXPECT_EQ(choice.status, PaymentPlan::NeedsChoice);
    EXPECT_EQ(choice.payment.life, 2);
}

TEST(PlanPayment, PayLifeXIsUnsupportedUntilXIsChosenThenPaysThatMuchLife)
{
    const Cost c = cost("2 B PayLife<X>");
    EXPECT_EQ(c.lifeXCount(), 1);
    EXPECT_FALSE(c.isSupported());
    const Cost priced = c.withX(4);
    EXPECT_EQ(priced.lifeXCount(), 0);
    const PaymentPlan plan = planPayment(priced, pool(0, 0, 2, 0, 1, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.life, 4);
    EXPECT_EQ(planPayment(c.withX(0), pool(0, 0, 1, 0, 2, 0), 0).payment.life, 0);
}

TEST(PlanPayment, WithXFixesEveryXCostPart)
{
    const Cost c = cost("X Sac<X/Creature> Discard<X/Card> ExileFromGrave<X/Card> SubCounter<X/KI> "
                        "tapXType<X/Food> PayLife<X>");
    EXPECT_EQ(c.mana.xCount(), 1);
    EXPECT_EQ(c.lifeXCount(), 1);
    const Cost priced = c.withX(3);
    EXPECT_EQ(priced.mana.xCount(), 0);
    EXPECT_EQ(priced.mana.genericAmount(), 3);
    EXPECT_EQ(priced.lifeXCount(), 0);
    for (const CostPart &part : priced.parts) {
        EXPECT_FALSE(part.amountIsX) << part.raw.toStdString();
        EXPECT_EQ(part.amount, 3) << part.raw.toStdString();
        EXPECT_EQ(part.amountText, QStringLiteral("3")) << part.raw.toStdString();
        EXPECT_TRUE(part.raw.contains(QStringLiteral("<3"))) << part.raw.toStdString();
    }
}

TEST(PlanPayment, UnsupportedCosts)
{
    const PaymentPlan x = planPayment(cost("X R"), pool(0, 0, 0, 5, 0, 0), 0);
    EXPECT_EQ(x.status, PaymentPlan::Unsupported);
    EXPECT_EQ(x.reasons, QStringList{"cost:X"});
    EXPECT_TRUE(x.payment.spend.isEmpty());

    const PaymentPlan sac = planPayment(cost("T Sac<1/CARDNAME>"), ManaPool(), 0);
    EXPECT_EQ(sac.status, PaymentPlan::Unsupported);
    EXPECT_EQ(sac.reasons, QStringList{"cost:Sac"});
    EXPECT_TRUE(sac.needsTap);

    Cost noCost;
    noCost.mana = ManaCost::parse("no cost");
    const PaymentPlan none = planPayment(noCost, pool(5, 0, 0, 0, 0, 0), 2);
    EXPECT_EQ(none.status, PaymentPlan::Unsupported);
    EXPECT_EQ(none.reasons, QStringList{"cost:no-cost"});
}

TEST(PlanPayment, ReduceModifierLowersGeneric)
{
    const CostModifier one =
        CostModifier::parse(ScriptAbility::parse("Mode$ ReduceCost | Type$ Spell | Activator$ You | Amount$ 1"));
    ASSERT_TRUE(one.isSupported());
    const PaymentPlan plan = planPayment(cost("2 U"), pool(0, 2, 0, 0, 0, 0), 0, {one});
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.effectiveCost.mana.genericAmount(), 1);
    EXPECT_EQ(plan.payment.spend, pool(0, 2, 0, 0, 0, 0));

    // A reduction applies after commander tax, so it can eat the tax.
    const PaymentPlan taxed = planPayment(cost("U"), pool(0, 2, 0, 0, 0, 0), 2, {one});
    EXPECT_EQ(taxed.effectiveCost.mana.genericAmount(), 1);
    EXPECT_EQ(taxed.status, PaymentPlan::Forced);
}

TEST(CheckPayment, AcceptsValidChoice)
{
    const Cost c = cost("1 W");
    const ManaPool p = pool(1, 1, 0, 1, 0, 0);
    EXPECT_EQ(checkPayment(c, p, pay(pool(1, 1, 0, 0, 0, 0))), QString());
    EXPECT_EQ(checkPayment(c, p, pay(pool(1, 0, 0, 1, 0, 0))), QString());

    const Cost hybrid = cost("WU PayLife<2>");
    EXPECT_EQ(checkPayment(hybrid, pool(1, 1, 0, 0, 0, 0), pay(pool(0, 1, 0, 0, 0, 0), 2)), QString());

    // The plan's effective cost includes commander tax.
    const PaymentPlan plan = planPayment(cost("G"), pool(0, 1, 0, 0, 3, 0), 2);
    ASSERT_EQ(plan.status, PaymentPlan::NeedsChoice);
    EXPECT_EQ(checkPayment(plan.effectiveCost, pool(0, 1, 0, 0, 3, 0), pay(pool(0, 1, 0, 0, 2, 0))), QString());
}

TEST(CheckPayment, NamesTheProblem)
{
    const Cost c = cost("1 W");
    const ManaPool p = pool(2, 1, 0, 0, 0, 0);
    EXPECT_TRUE(checkPayment(c, p, pay(pool(2, 1, 0, 0, 0, 0))).startsWith("overpaid"));
    EXPECT_TRUE(checkPayment(c, p, pay(pool(1, 0, 0, 0, 0, 0))).startsWith("underpaid"));
    EXPECT_TRUE(checkPayment(c, pool(0, 2, 0, 0, 0, 0), pay(pool(0, 2, 0, 0, 0, 0))).startsWith("wrong colour"));
    EXPECT_TRUE(checkPayment(c, p, pay(pool(0, 0, 0, 2, 0, 0))).startsWith("not in pool"));
    EXPECT_TRUE(
        checkPayment(cost("C"), pool(1, 0, 0, 0, 0, 1), pay(pool(1, 0, 0, 0, 0, 0))).startsWith("wrong colour"));
    EXPECT_TRUE(checkPayment(cost("PayLife<2>"), ManaPool(), pay(ManaPool(), 1)).startsWith("wrong life"));
    EXPECT_TRUE(checkPayment(cost("X"), pool(3, 0, 0, 0, 0, 0), pay(pool(3, 0, 0, 0, 0, 0))).contains("cost:X"));
}

TEST(PlanPayment, PhyrexianShardIsPaidWithColourOrTwoLifeAndNeverForcesLife)
{
    // The colour is in the pool: mana or 2 life, the caster picks.
    const PaymentPlan both = planPayment(cost("1 BP"), pool(0, 0, 1, 0, 1, 0), 0);
    EXPECT_EQ(both.status, PaymentPlan::NeedsChoice);
    // Only the life way is payable: still the caster's pick, never taken automatically.
    const PaymentPlan lifeOnly = planPayment(cost("1 BP"), pool(0, 0, 0, 0, 1, 0), 0);
    EXPECT_EQ(lifeOnly.status, PaymentPlan::NeedsChoice);
    // Nothing payable at all.
    EXPECT_EQ(planPayment(cost("BP 1"), ManaPool(), 0).status, PaymentPlan::Insufficient);

    const Cost c = cost("1 BP");
    const ManaPool p = pool(0, 0, 1, 0, 1, 0);
    EXPECT_TRUE(checkPayment(c, p, pay(pool(0, 0, 1, 0, 1, 0))).isEmpty());     // 1 + B, no life
    EXPECT_TRUE(checkPayment(c, p, pay(pool(0, 0, 0, 0, 1, 0), 2)).isEmpty());  // 1, 2 life
    EXPECT_FALSE(checkPayment(c, p, pay(pool(0, 0, 0, 0, 1, 0), 0)).isEmpty()); // life owed
    EXPECT_FALSE(checkPayment(c, p, pay(pool(0, 0, 1, 0, 1, 0), 2)).isEmpty()); // life not owed
}

TEST(PlanPayment, PhyrexianLifeAddsToCostLifeAndHybridPhyrexianTakesEitherColour)
{
    const PaymentPlan plan = planPayment(cost("WP PayLife<1>"), pool(0, 0, 0, 0, 0, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::NeedsChoice);
    EXPECT_EQ(plan.payment.life, 1); // only the cost's own life is filled in
    const Cost c = cost("WP PayLife<1>");
    EXPECT_TRUE(checkPayment(c, ManaPool(), pay(ManaPool(), 3)).isEmpty());

    const Cost hybrid = cost("WUP");
    EXPECT_EQ(planPayment(hybrid, pool(0, 1, 0, 0, 0, 0), 0).status, PaymentPlan::NeedsChoice);
    EXPECT_TRUE(checkPayment(hybrid, pool(0, 1, 0, 0, 0, 0), pay(pool(0, 1, 0, 0, 0, 0))).isEmpty());
    EXPECT_TRUE(checkPayment(hybrid, ManaPool(), pay(ManaPool(), 2)).isEmpty());
}

TEST(PlanPayment, TwobridShardIsOneColourOrTwoOfAnything)
{
    // One W covers it.
    const PaymentPlan one = planPayment(cost("2W"), pool(1, 0, 0, 0, 0, 0), 0);
    ASSERT_EQ(one.status, PaymentPlan::Forced);
    EXPECT_EQ(one.payment.spend, pool(1, 0, 0, 0, 0, 0));
    // No W: two mana of one type pay.
    const PaymentPlan two = planPayment(cost("2W"), pool(0, 0, 0, 2, 0, 0), 0);
    ASSERT_EQ(two.status, PaymentPlan::Forced);
    EXPECT_EQ(two.payment.spend, pool(0, 0, 0, 2, 0, 0));
    // A single off-colour mana is a shortfall.
    EXPECT_EQ(planPayment(cost("2W"), pool(0, 0, 0, 1, 0, 0), 0).status, PaymentPlan::Insufficient);
    // Both ways are payable: the caster picks.
    EXPECT_EQ(planPayment(cost("2W"), pool(1, 0, 0, 2, 0, 0), 0).status, PaymentPlan::NeedsChoice);

    const Cost c = cost("2W");
    EXPECT_TRUE(checkPayment(c, pool(1, 0, 0, 2, 0, 0), pay(pool(1, 0, 0, 0, 0, 0))).isEmpty());
    EXPECT_TRUE(checkPayment(c, pool(1, 0, 0, 2, 0, 0), pay(pool(0, 0, 0, 2, 0, 0))).isEmpty());
    EXPECT_EQ(checkPayment(c, pool(0, 0, 0, 3, 0, 0), pay(pool(0, 0, 0, 3, 0, 0))),
              QStringLiteral("overpaid: pays 3 mana, cost is 2"));
    EXPECT_FALSE(checkPayment(c, pool(0, 0, 0, 1, 0, 0), pay(pool(0, 0, 0, 1, 0, 0))).isEmpty());
}

TEST(PlanPayment, SnowShardIsPaidWithAnyManaAndNoted)
{
    const PaymentPlan plan = planPayment(cost("S R"), pool(0, 0, 0, 2, 0, 0), 0);
    ASSERT_EQ(plan.status, PaymentPlan::Forced);
    EXPECT_EQ(plan.payment.spend, pool(0, 0, 0, 2, 0, 0));
    EXPECT_EQ(plan.notes.size(), 1);
    EXPECT_TRUE(planPayment(cost("R"), pool(0, 0, 0, 1, 0, 0), 0).notes.isEmpty());
}

TEST(CostPaymentTest, BeholdExileIsTakenOutOfTheModifiers)
{
    CostModifier raise;
    raise.kind = CostModifier::Kind::Raise;
    raise.extraParts = Cost::parse(QStringLiteral("BeholdExile<1/Elf>")).parts;
    QList<CostModifier> modifiers{raise};
    const auto behold = takeBeholdExile(modifiers);
    ASSERT_TRUE(behold.has_value());
    EXPECT_EQ(behold->count, 1);
    EXPECT_TRUE(modifiers.first().extraParts.isEmpty());

    QList<CostModifier> twice{raise, raise};
    EXPECT_FALSE(takeBeholdExile(twice).has_value());
    EXPECT_EQ(twice.first().extraParts.size(), 1) << "left in the cost: paid by hand";
}

namespace
{
QStringList manaReasons(const char *cost)
{
    const auto script = CardScript::parse(QStringLiteral("Name:N\nTypes:Artifact\nA:AB$ Mana | Cost$ ") +
                                          QString::fromLatin1(cost) + QStringLiteral(" | Produced$ G\n"));
    return manaAbilityReasons(script.faces[0], 0);
}

ManaAbility manaOf(const char *cost)
{
    const auto script = CardScript::parse(QStringLiteral("Name:N\nTypes:Artifact\nA:AB$ Mana | Cost$ ") +
                                          QString::fromLatin1(cost) + QStringLiteral(" | Produced$ G\n"));
    return manaAbilities(script.faces[0]).value(0);
}
} // namespace

TEST(ManaCostSelfLeaves, ExileAndReturnOfTheSourceAreRun)
{
    EXPECT_TRUE(manaReasons("T Exile<1/CARDNAME>").isEmpty());
    EXPECT_TRUE(manaReasons("T Exile<1/CARDNAME/this artifact>").isEmpty());
    EXPECT_TRUE(manaReasons("2 Return<1/CARDNAME>").isEmpty());
    EXPECT_TRUE(manaReasons("T ExileFromGrave<1/Card>").isEmpty()) << "a card pick from the graveyard";
    EXPECT_TRUE(manaReasons("T Exile<1/Creature>").isEmpty()) << "a picked permanent is exiled";
    const ManaAbility exile = manaOf("T Exile<1/CARDNAME>");
    EXPECT_TRUE(exile.sacrificesSelf);
    EXPECT_EQ(exile.selfDestination, QStringLiteral("Exile"));
    EXPECT_EQ(manaOf("T Return<1/CARDNAME>").selfDestination, QStringLiteral("Hand"));
    EXPECT_TRUE(manaOf("T Sac<1/CARDNAME>").selfDestination.isEmpty()) << "a sacrifice goes to the graveyard";
}

TEST(ManaCostSelfLeaves, OtherFormsStayManualWithTheirPartNamed)
{
    EXPECT_EQ(manaReasons("T Exile<2/CARDNAME>"), QStringList{QStringLiteral("mana-cost:Exile<2/CARDNAME>")});
    EXPECT_FALSE(manaReasons("T Exile<X/CARDNAME>").isEmpty());
    EXPECT_FALSE(manaReasons("T Exile<1/CARDNAME> Sac<1/CARDNAME>").isEmpty()) << "two self-leaving parts";
    EXPECT_EQ(manaReasons("T ExileFromGrave<X/Card>"), QStringList{QStringLiteral("mana-cost:ExileFromGrave<X/Card>")});
}

TEST(PlanPayment, SetCostFloorStillAppliesWhenPhyrexianShardsArePaidWithLife)
{
    // CR 601.2f: life-or-mana is chosen before the RaiseTo floor applies, so a life-paid spell still costs {3}.
    const CostModifier sphere = CostModifier::parseSetCost(ScriptAbility::parse(
        QStringLiteral("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True")));
    const ManaPool plenty = pool(0, 0, 3, 0, 0, 3);

    const Cost dismember = applyCostModifiers(cost("1 BP BP"), {sphere});
    EXPECT_EQ(checkPayment(dismember, plenty, pay(pool(0, 0, 0, 0, 0, 3), 4)), QString());
    EXPECT_NE(checkPayment(dismember, plenty, pay(pool(0, 0, 0, 0, 0, 1), 4)), QString());
    EXPECT_EQ(checkPayment(dismember, plenty, pay(pool(0, 0, 2, 0, 0, 1))), QString());

    const Cost probe = applyCostModifiers(cost("UP"), {sphere});
    const ManaPool blue = pool(0, 3, 0, 0, 0, 0);
    EXPECT_EQ(checkPayment(probe, blue, pay(pool(0, 3, 0, 0, 0, 0), 2)), QString());
    EXPECT_NE(checkPayment(probe, blue, pay(pool(0, 2, 0, 0, 0, 0), 2)), QString());
}
