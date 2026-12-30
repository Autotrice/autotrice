// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors

#include <QElapsedTimer>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rules/autotap.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>
#include <random>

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

int maskOf(std::initializer_list<QChar> letters)
{
    int mask = 0;
    for (const QChar c : letters) {
        const int idx = ManaPool::indexOf(c);
        if (idx >= 0) {
            mask |= (1 << idx);
        }
    }
    return mask;
}

AutoTapOption fixedOpt(const ManaPool &fixed, int abilityIndex = 0)
{
    AutoTapOption opt;
    opt.abilityIndex = abilityIndex;
    opt.fixed = fixed;
    return opt;
}

AutoTapOption chooseOpt(int mask, int count = 1, int abilityIndex = 0)
{
    AutoTapOption opt;
    opt.abilityIndex = abilityIndex;
    opt.chooseCount = count;
    opt.chooseMask = mask;
    return opt;
}

AutoTapPermanent
makeLand(int id, const QString &name, QList<AutoTapOption> options, bool isBasic = false, bool isSnow = false)
{
    AutoTapPermanent p;
    p.cardId = id;
    p.cardName = name;
    p.isLand = true;
    p.isBasic = isBasic;
    p.isSnow = isSnow;
    p.options = std::move(options);
    return p;
}

AutoTapPermanent makeBasic(int id, const QString &name, QChar color, bool isSnow = false)
{
    ManaPool mp;
    mp.at(ManaPool::indexOf(color)) = 1;
    return makeLand(id, name, {fixedOpt(mp)}, true, isSnow);
}

AutoTapPermanent makePainland(int id, const QString &name, QChar c1, QChar c2)
{
    AutoTapOption colorless = fixedOpt(pool(0, 0, 0, 0, 0, 1), 0);
    AutoTapOption colored = chooseOpt(maskOf({c1, c2}), 1, 1);
    colored.lifeLoss = 1;
    colored.warning = QStringLiteral("%1 deals 1 damage to you").arg(name);
    return makeLand(id, name, {colorless, colored});
}

AutoTapPermanent makeCreatureDork(int id, const QString &name, QList<AutoTapOption> options)
{
    AutoTapPermanent p;
    p.cardId = id;
    p.cardName = name;
    p.isCreature = true;
    p.options = std::move(options);
    return p;
}

QList<int> tappedIds(const AutoTapPlan &plan)
{
    QList<int> ids;
    for (const AutoTapStep &step : plan.steps) {
        ids.append(step.cardId);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

} // namespace

TEST(AutoTapTest, UnsupportedAndNoCostAreInfeasible)
{
    const QList<AutoTapPermanent> lands = {makeBasic(1, "Plains", 'W')};
    EXPECT_FALSE(planAutoTap(cost("X W"), {}, lands).feasible);
    EXPECT_FALSE(planAutoTap(cost("Sac<1/Creature>"), {}, lands).feasible);

    Cost noCost;
    noCost.mana.noCost = true;
    EXPECT_FALSE(planAutoTap(noCost, {}, lands).feasible);

    Cost invalidCost = cost("W");
    invalidCost.mana.valid = false;
    EXPECT_FALSE(planAutoTap(invalidCost, {}, lands).feasible);
}

TEST(AutoTapTest, ZeroCostAndFloatingOnlyAreFeasible)
{
    const QList<AutoTapPermanent> lands = {makeBasic(1, "Plains", 'W')};
    const AutoTapPlan zero = planAutoTap(cost("0"), {}, lands);
    EXPECT_TRUE(zero.feasible);
    EXPECT_TRUE(zero.steps.isEmpty());
    EXPECT_EQ(zero.spend, ManaPool());

    AutoTapFloating fl;
    fl.restricted = pool(1, 0, 0, 0, 0, 0);
    fl.temporary = pool(0, 1, 0, 0, 0, 0);
    fl.persistent = pool(0, 0, 0, 0, 1, 0);
    const AutoTapPlan flPlan = planAutoTap(cost("1 W"), fl, lands);
    ASSERT_TRUE(flPlan.feasible);
    EXPECT_TRUE(flPlan.steps.isEmpty());
    // Must spend restricted W + temporary U, leaving persistent G
    EXPECT_EQ(flPlan.spend, pool(1, 1, 0, 0, 0, 0));
    EXPECT_TRUE(flPlan.excess.isEmpty());
}

// 1. Costless before painland
TEST(AutoTapTest, CostlessBeforePainland)
{
    const AutoTapPermanent adarkar = makePainland(1, "Adarkar Wastes", 'W', 'U');
    const AutoTapPermanent plains = makeBasic(2, "Plains", 'W');
    const AutoTapPermanent island = makeBasic(3, "Island", 'U');

    // {1}{W}: uses Adarkar {C} + Plains {W}, 0 lifeLoss!
    const AutoTapPlan freePlan = planAutoTap(cost("1 W"), {}, {adarkar, plains});
    ASSERT_TRUE(freePlan.feasible);
    EXPECT_EQ(freePlan.tapLifeLoss, 0);
    EXPECT_EQ(freePlan.life, 0);
    EXPECT_EQ(tappedIds(freePlan), (QList<int>{1, 2}));
    EXPECT_TRUE(freePlan.warnings.isEmpty());

    // {W}{U} with only Adarkar Wastes + Plains: must use Adarkar {U} for 1 dmg with warning
    const AutoTapPlan painPlan = planAutoTap(cost("W U"), {}, {adarkar, plains});
    ASSERT_TRUE(painPlan.feasible);
    EXPECT_EQ(painPlan.tapLifeLoss, 1);
    EXPECT_EQ(tappedIds(painPlan), (QList<int>{1, 2}));
    EXPECT_TRUE(painPlan.warnings.contains("Adarkar Wastes deals 1 damage to you"));

    // allowCostedTaps = false refuses the painland tap
    const AutoTapPlan noCosted = planAutoTap(cost("W U"), {}, {adarkar, plains}, {}, 40, true, false);
    EXPECT_FALSE(noCosted.feasible);
    Q_UNUSED(island);
}

// 2. Lethal self-damage guardrail
TEST(AutoTapTest, LethalSelfDamageGuardrail)
{
    const AutoTapPermanent adarkar = makePainland(1, "Adarkar Wastes", 'W', 'U');
    const AutoTapPermanent plains = makeBasic(2, "Plains", 'W');

    // At 1 life, 1 damage from Adarkar Wastes is lethal -> refused
    EXPECT_FALSE(planAutoTap(cost("W U"), {}, {adarkar, plains}, {}, 1, true, true).feasible);

    // At 2 life, 1 damage leaves 1 life -> allowed
    const AutoTapPlan atTwo = planAutoTap(cost("W U"), {}, {adarkar, plains}, {}, 2, true, true);
    EXPECT_TRUE(atTwo.feasible);
    EXPECT_EQ(atTwo.tapLifeLoss, 1);

    // PayLife<2> at 2 life is allowed (exact), at 1 life is refused, and with canLoseLife=false is refused
    EXPECT_TRUE(planAutoTap(cost("W PayLife<2>"), {}, {plains}, {}, 2, true).feasible);
    EXPECT_FALSE(planAutoTap(cost("W PayLife<2>"), {}, {plains}, {}, 1, true).feasible);
    EXPECT_FALSE(planAutoTap(cost("W PayLife<2>"), {}, {plains}, {}, 40, false).feasible);
    // PayLife<1> + tapLifeLoss 1 at 2 life -> 1 + 1 >= 2 -> lethal, refused!
    EXPECT_FALSE(planAutoTap(cost("W U PayLife<1>"), {}, {adarkar, plains}, {}, 2, true).feasible);
}

// 3. Dual vs basics
TEST(AutoTapTest, DualPreservedOverBasics)
{
    const AutoTapPermanent island = makeBasic(1, "Island", 'U');
    const AutoTapPermanent swamp = makeBasic(2, "Swamp", 'B');
    const AutoTapPermanent wateryGrave = makeLand(3, "Watery Grave", {chooseOpt(maskOf({'U', 'B'}))});

    const AutoTapPlan plan = planAutoTap(cost("1 U"), {}, {island, swamp, wateryGrave});
    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(tappedIds(plan), (QList<int>{1, 2}));
    EXPECT_EQ(plan.spend, pool(0, 1, 1, 0, 0, 0));
}

// 4. Rainbow depth
TEST(AutoTapTest, RainbowLandsPreservedOverBasics)
{
    const int wubrg = maskOf({'W', 'U', 'B', 'R', 'G'});
    const AutoTapPermanent tower1 = makeLand(1, "Command Tower", {chooseOpt(wubrg)});
    const AutoTapPermanent tower2 = makeLand(2, "Command Tower", {chooseOpt(wubrg)});
    const AutoTapPermanent forest = makeBasic(3, "Forest", 'G');
    const AutoTapPermanent island = makeBasic(4, "Island", 'U');

    const AutoTapPlan plan = planAutoTap(cost("1 G"), {}, {tower1, tower2, forest, island});
    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(tappedIds(plan), (QList<int>{3, 4}));
}

// 5. Bipartite matching trap
TEST(AutoTapTest, BipartiteMatchingTrapAvoided)
{
    const AutoTapPermanent wg = makeLand(1, "Watery Grave", {chooseOpt(maskOf({'U', 'B'}))});
    const AutoTapPermanent bp = makeLand(2, "Breeding Pool", {chooseOpt(maskOf({'G', 'U'}))});
    const AutoTapPermanent sg = makeLand(3, "Stomping Ground", {chooseOpt(maskOf({'R', 'G'}))});
    const AutoTapPermanent mt = makeBasic(4, "Mountain", 'R');

    const AutoTapPlan plan = planAutoTap(cost("U G"), {}, {wg, bp, sg, mt});
    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(plan.steps.size(), 2);
    const QList<int> tapped = tappedIds(plan);
    // Must NOT tap Watery Grave + Breeding Pool (which only leaves {R, G} = 2 colors).
    // Tapping Stomping Ground + either Breeding Pool or Watery Grave leaves 3 distinct colors!
    EXPECT_NE(tapped, (QList<int>{1, 2}));
    EXPECT_TRUE(tapped.contains(3));
    EXPECT_EQ(plan.spend, pool(0, 1, 0, 0, 1, 0));
}

// 6. Painland {C} vs basic
TEST(AutoTapTest, PainlandColorlessVsBasicReachability)
{
    const AutoTapPermanent swamp1 = makeBasic(1, "Swamp", 'B');
    const AutoTapPermanent swamp2 = makeBasic(2, "Swamp", 'B');
    const AutoTapPermanent llanowar = makePainland(3, "Llanowar Wastes", 'B', 'G');

    // {1} with Swamp, Swamp, Llanowar Wastes -> taps Swamp to preserve {G} reachability on Llanowar Wastes
    const AutoTapPlan plan1 = planAutoTap(cost("1"), {}, {swamp1, swamp2, llanowar});
    ASSERT_TRUE(plan1.feasible);
    EXPECT_EQ(plan1.tapLifeLoss, 0);
    EXPECT_EQ(tappedIds(plan1), (QList<int>{1}));

    // {1}{B} with Swamp, Forest, Llanowar Wastes -> taps Llanowar Wastes ({C}) + Swamp ({B}) to keep free Forest
    const AutoTapPermanent forest = makeBasic(4, "Forest", 'G');
    const AutoTapPlan plan2 = planAutoTap(cost("1 B"), {}, {swamp1, forest, llanowar});
    ASSERT_TRUE(plan2.feasible);
    EXPECT_EQ(plan2.tapLifeLoss, 0);
    EXPECT_EQ(tappedIds(plan2), (QList<int>{1, 3}));
}

// 7. Sol Ring ({C}{C}) vs colored lands & Wastes
TEST(AutoTapTest, SolRingAndChunkyGranularity)
{
    AutoTapPermanent solRing;
    solRing.cardId = 1;
    solRing.cardName = "Sol Ring";
    solRing.isLand = false;
    solRing.options = {fixedOpt(pool(0, 0, 0, 0, 0, 2))};

    const AutoTapPermanent plains = makeBasic(2, "Plains", 'W');
    const AutoTapPermanent island = makeBasic(3, "Island", 'U');
    const AutoTapPermanent wastes1 = makeLand(4, "Wastes", {fixedOpt(pool(0, 0, 0, 0, 0, 1))}, true);
    const AutoTapPermanent wastes2 = makeLand(5, "Wastes", {fixedOpt(pool(0, 0, 0, 0, 0, 1))}, true);

    // {2} with Sol Ring + Plains + Island -> taps Sol Ring
    const AutoTapPlan p2 = planAutoTap(cost("2"), {}, {solRing, plains, island});
    ASSERT_TRUE(p2.feasible);
    EXPECT_EQ(tappedIds(p2), (QList<int>{1}));
    EXPECT_TRUE(p2.excess.isEmpty());

    // {1} with Sol Ring + Plains -> taps Plains (0 excess beats 1 excess)
    const AutoTapPlan p1 = planAutoTap(cost("1"), {}, {solRing, plains});
    ASSERT_TRUE(p1.feasible);
    EXPECT_EQ(tappedIds(p1), (QList<int>{2}));
    EXPECT_TRUE(p1.excess.isEmpty());

    // {2} with Sol Ring + 2x Wastes -> taps Sol Ring (chunkier granularity & fewer taps)
    const AutoTapPlan p2Wastes = planAutoTap(cost("2"), {}, {solRing, wastes1, wastes2});
    ASSERT_TRUE(p2Wastes.feasible);
    EXPECT_EQ(tappedIds(p2Wastes), (QList<int>{1}));
    EXPECT_TRUE(p2Wastes.excess.isEmpty());
}

// 8. Floating mana priority (restricted -> temporary -> persistent before tapping lands)
TEST(AutoTapTest, FloatingManaPriorityOrder)
{
    const AutoTapPermanent forest = makeBasic(1, "Forest", 'G');
    const AutoTapPermanent island = makeBasic(2, "Island", 'U');

    AutoTapFloating fl;
    fl.restricted = pool(1, 0, 0, 0, 0, 0); // 1W
    fl.temporary = pool(0, 0, 1, 0, 0, 0);  // 1B
    fl.persistent = pool(0, 0, 0, 1, 0, 0); // 1R

    // Cost {1}{G}: spends restricted 1W for {1}, taps Forest for {G}, keeps temporary 1B & persistent 1R
    const AutoTapPlan p1 = planAutoTap(cost("1 G"), fl, {forest, island});
    ASSERT_TRUE(p1.feasible);
    EXPECT_EQ(tappedIds(p1), (QList<int>{1}));
    EXPECT_EQ(p1.spend, pool(1, 0, 0, 0, 1, 0));

    // Cost {2}{G}: spends restricted 1W + temporary 1B for {2}, taps Forest for {G}, keeps persistent 1R
    const AutoTapPlan p2 = planAutoTap(cost("2 G"), fl, {forest, island});
    ASSERT_TRUE(p2.feasible);
    EXPECT_EQ(tappedIds(p2), (QList<int>{1}));
    EXPECT_EQ(p2.spend, pool(1, 0, 1, 0, 1, 0));

    // Cost {3}{G}: spends all 3 floating (W, B, R) + taps Forest
    const AutoTapPlan p3 = planAutoTap(cost("3 G"), fl, {forest, island});
    ASSERT_TRUE(p3.feasible);
    EXPECT_EQ(tappedIds(p3), (QList<int>{1}));
    EXPECT_EQ(p3.spend, pool(1, 0, 1, 1, 1, 0));
}

// 9. Restricted mana source tapped first on matching spell
TEST(AutoTapTest, RestrictedSourceTappedFirstOnMatchingSpell)
{
    AutoTapOption zigOpt = chooseOpt(maskOf({'W', 'U', 'B', 'R', 'G'}));
    zigOpt.restricted = true;
    const AutoTapPermanent ziggurat = makeLand(1, "Ancient Ziggurat", {zigOpt});
    const AutoTapPermanent forest = makeBasic(2, "Forest", 'G');
    const AutoTapPermanent island = makeBasic(3, "Island", 'U');

    const AutoTapPlan plan = planAutoTap(cost("1 G"), {}, {ziggurat, forest, island});
    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(plan.steps.size(), 2);
    EXPECT_TRUE(tappedIds(plan).contains(1));
}

// 10. Utility & combat & snow preservation
TEST(AutoTapTest, UtilityCombatAndSnowPreservation)
{
    const AutoTapPermanent forest = makeBasic(1, "Forest", 'G');
    const AutoTapPermanent llanowarElves = makeCreatureDork(2, "Llanowar Elves", {fixedOpt(pool(0, 0, 0, 0, 1, 0))});
    const AutoTapPlan pElves = planAutoTap(cost("G"), {}, {llanowarElves, forest});
    ASSERT_TRUE(pElves.feasible);
    EXPECT_EQ(tappedIds(pElves), (QList<int>{1}));

    const AutoTapPermanent wastes = makeLand(3, "Wastes", {fixedOpt(pool(0, 0, 0, 0, 0, 1))});
    AutoTapPermanent utilityLand = makeLand(4, "Utility Wastes", {fixedOpt(pool(0, 0, 0, 0, 0, 1))});
    utilityLand.hasNonManaTapAbility = true;
    const AutoTapPlan pUtil = planAutoTap(cost("1"), {}, {utilityLand, wastes});
    ASSERT_TRUE(pUtil.feasible);
    EXPECT_EQ(tappedIds(pUtil), (QList<int>{3}));

    const AutoTapPermanent snowForest = makeBasic(5, "Snow-Covered Forest", 'G', true);
    // Non-snow cost: prefers regular Forest over Snow-Covered Forest
    const AutoTapPlan pNonSnowCost = planAutoTap(cost("G"), {}, {snowForest, forest});
    ASSERT_TRUE(pNonSnowCost.feasible);
    EXPECT_EQ(tappedIds(pNonSnowCost), (QList<int>{1}));

    // Snow cost {S}: prefers Snow-Covered Forest over regular Forest
    const AutoTapPlan pSnowCost = planAutoTap(cost("S"), {}, {forest, snowForest});
    ASSERT_TRUE(pSnowCost.feasible);
    EXPECT_EQ(tappedIds(pSnowCost), (QList<int>{5}));
    EXPECT_TRUE(pSnowCost.warnings.isEmpty());

    // Snow cost {S}{S} with only 1 snow source: taps snow + regular and emits warning
    const AutoTapPlan pSnowFallback = planAutoTap(cost("S S"), {}, {forest, snowForest});
    ASSERT_TRUE(pSnowFallback.feasible);
    EXPECT_EQ(tappedIds(pSnowFallback), (QList<int>{1, 5}));
    EXPECT_FALSE(pSnowFallback.warnings.isEmpty());
}

// 11. TapsForMana multi-mana & Mirari's Wake reflectBonusCopies
TEST(AutoTapTest, TapsForManaMultiManaAndReflectBonus)
{
    const AutoTapPermanent wildGrowthSwamp = makeLand(1, "Wild Growth Swamp", {fixedOpt(pool(0, 0, 1, 0, 1, 0))});
    const AutoTapPermanent plains = makeBasic(2, "Plains", 'W');

    // {B}{G} taps Wild Growth Swamp alone, 0 excess
    const AutoTapPlan pWG = planAutoTap(cost("B G"), {}, {wildGrowthSwamp, plains});
    ASSERT_TRUE(pWG.feasible);
    EXPECT_EQ(tappedIds(pWG), (QList<int>{1}));
    EXPECT_EQ(pWG.steps.first().produced, "BG");
    EXPECT_TRUE(pWG.excess.isEmpty());

    // {G} taps Wild Growth Swamp, leaves 1B floating excess with warning
    const AutoTapPlan pWGExcess = planAutoTap(cost("G"), {}, {wildGrowthSwamp});
    ASSERT_TRUE(pWGExcess.feasible);
    EXPECT_EQ(pWGExcess.spend, pool(0, 0, 0, 0, 1, 0));
    EXPECT_EQ(pWGExcess.excess, pool(0, 0, 1, 0, 0, 0));
    EXPECT_TRUE(pWGExcess.warnings.contains("Leaves 1B floating"));

    // Mirari's Wake choose-land with reflectBonusCopies = 1, reflectBonusChoiceCount = 1
    AutoTapOption wakeOpt = chooseOpt(maskOf({'W', 'U', 'B', 'R', 'G'}), 1);
    wakeOpt.reflectBonusCopies = 1;
    wakeOpt.reflectBonusChoiceCount = 1;
    const AutoTapPermanent wakeTower = makeLand(3, "Wake Tower", {wakeOpt});
    const AutoTapPermanent plains2 = makeBasic(4, "Plains", 'W');

    // {1}{G} with Wake Tower + Plains: tapping Wake Tower choosing G produces GG (0 excess, leaves Plains)
    const AutoTapPlan pWake = planAutoTap(cost("1 G"), {}, {wakeTower, plains2});
    ASSERT_TRUE(pWake.feasible);
    EXPECT_EQ(tappedIds(pWake), (QList<int>{3}));
    EXPECT_EQ(pWake.steps.first().choice, (QStringList{"G", "bonus:G"}));
    EXPECT_EQ(pWake.steps.first().produced, "GG");
    EXPECT_EQ(pWake.spend, pool(0, 0, 0, 0, 2, 0));
    EXPECT_TRUE(pWake.excess.isEmpty());

    // Mirari's Wake on a 2-color dual + Forest + Island for {1}{G}: ColorSpaceScore ties (32000),
    // fewer tapped permanents (1 < 2) picks the Wake dual alone
    AutoTapOption wakeDualOpt = chooseOpt(maskOf({'G', 'U'}), 1);
    wakeDualOpt.reflectBonusCopies = 1;
    wakeDualOpt.reflectBonusChoiceCount = 1;
    const AutoTapPermanent wakeDual = makeLand(7, "Wake Dual", {wakeDualOpt});
    const AutoTapPermanent forest = makeBasic(8, "Forest", 'G');
    const AutoTapPermanent island = makeBasic(9, "Island", 'U');
    const AutoTapPlan pWakeDual = planAutoTap(cost("1 G"), {}, {wakeDual, forest, island});
    ASSERT_TRUE(pWakeDual.feasible);
    EXPECT_EQ(tappedIds(pWakeDual), (QList<int>{7}));
    EXPECT_EQ(pWakeDual.steps.first().choice, (QStringList{"G", "bonus:G"}));
    EXPECT_EQ(pWakeDual.steps.first().produced, "GG");
    EXPECT_TRUE(pWakeDual.excess.isEmpty());

    // anyColorBonusPicks = 1 on a Forest
    AutoTapOption anyBonusOpt = fixedOpt(pool(0, 0, 0, 0, 1, 0));
    anyBonusOpt.anyColorBonusPicks = 1;
    const AutoTapPermanent bonusForest = makeLand(6, "Bonus Forest", {anyBonusOpt});
    const AutoTapPlan pBonus = planAutoTap(cost("U G"), {}, {bonusForest});
    ASSERT_TRUE(pBonus.feasible);
    EXPECT_EQ(pBonus.steps.first().choice, (QStringList{"bonus:U"}));
    EXPECT_EQ(pBonus.steps.first().produced, "UG");
    EXPECT_EQ(pBonus.spend, pool(0, 1, 0, 0, 1, 0));
}

// 12. Hybrid, Twobrid, Phyrexian, and ManaConversion
TEST(AutoTapTest, HybridTwoBridPhyrexianAndManaConversion)
{
    const AutoTapPermanent plains = makeBasic(1, "Plains", 'W');
    const AutoTapPermanent island = makeBasic(2, "Island", 'U');
    const AutoTapPermanent mountain = makeBasic(3, "Mountain", 'R');

    // Hybrid {W/U}: pays U or W cleanly
    const AutoTapPlan pHyb = planAutoTap(cost("WU"), {}, {island});
    ASSERT_TRUE(pHyb.feasible);
    EXPECT_EQ(pHyb.spend, pool(0, 1, 0, 0, 0, 0));

    // Twobrid {2/W}: with Plains + Island + Mountain, prefers 1W (leaves Island + Mountain) over 2 generic
    const AutoTapPlan pTwoBrid = planAutoTap(cost("2W"), {}, {plains, island, mountain});
    ASSERT_TRUE(pTwoBrid.feasible);
    EXPECT_EQ(tappedIds(pTwoBrid), (QList<int>{1}));
    EXPECT_EQ(pTwoBrid.spend, pool(1, 0, 0, 0, 0, 0));

    // Twobrid {2/W} with only Island + Mountain: pays 2 generic
    const AutoTapPlan pTwoBridGen = planAutoTap(cost("2W"), {}, {island, mountain});
    ASSERT_TRUE(pTwoBridGen.feasible);
    EXPECT_EQ(tappedIds(pTwoBridGen), (QList<int>{2, 3}));

    // Phyrexian {W/P}: prefers paying W over 2 life
    const AutoTapPlan pPhyrMana = planAutoTap(cost("WP"), {}, {plains});
    ASSERT_TRUE(pPhyrMana.feasible);
    EXPECT_EQ(tappedIds(pPhyrMana), (QList<int>{1}));
    EXPECT_EQ(pPhyrMana.life, 0);

    // Phyrexian {W/P}: falls back to 2 life when no white mana available
    const AutoTapPlan pPhyrLife = planAutoTap(cost("WP"), {}, {island});
    ASSERT_TRUE(pPhyrLife.feasible);
    EXPECT_TRUE(pPhyrLife.steps.isEmpty());
    EXPECT_EQ(pPhyrLife.life, 2);
    EXPECT_EQ(pPhyrLife.tapLifeLoss, 0);

    // ManaConversion: any-color conversion lets Forest pay {U}
    const AutoTapPermanent forest = makeBasic(4, "Forest", 'G');
    ManaConversion anyColor;
    anyColor.allowAnyColor();
    const AutoTapPlan pConv = planAutoTap(cost("U"), {}, {forest}, anyColor);
    ASSERT_TRUE(pConv.feasible);
    EXPECT_EQ(tappedIds(pConv), (QList<int>{4}));
    EXPECT_EQ(pConv.spend, pool(0, 0, 0, 0, 1, 0));
    EXPECT_TRUE(checkPayment(cost("U"), pool(0, 0, 0, 0, 1, 0), {pConv.spend, pConv.life}, anyColor).isEmpty());
}

// 13. Determinism across shuffled input order
TEST(AutoTapTest, DeterministicUnderInputShuffling)
{
    const int wubrg = maskOf({'W', 'U', 'B', 'R', 'G'});
    QList<AutoTapPermanent> board = {
        makeBasic(10, "Forest", 'G'),
        makeBasic(20, "Forest", 'G'),
        makeBasic(30, "Island", 'U'),
        makeLand(40, "Breeding Pool", {chooseOpt(maskOf({'G', 'U'}))}),
        makeLand(50, "Command Tower", {chooseOpt(wubrg)}),
        makeCreatureDork(60, "Birds of Paradise", {chooseOpt(wubrg)}),
    };
    const Cost spell = cost("2 G U");
    const AutoTapPlan baseline = planAutoTap(spell, {}, board);
    ASSERT_TRUE(baseline.feasible);

    std::mt19937 rng(42);
    for (int trial = 0; trial < 10; ++trial) {
        QList<AutoTapPermanent> shuffled = board;
        std::shuffle(shuffled.begin(), shuffled.end(), rng);
        const AutoTapPlan run = planAutoTap(spell, {}, shuffled);
        ASSERT_TRUE(run.feasible);
        EXPECT_EQ(tappedIds(run), tappedIds(baseline));
        EXPECT_EQ(run.spend, baseline.spend);
        EXPECT_EQ(run.excess, baseline.excess);
    }
}

// 14. Large-board performance (500 identical 5-color creatures + 20 varied lands)
TEST(AutoTapTest, LargeBoardPerformance)
{
    const int wubrg = maskOf({'W', 'U', 'B', 'R', 'G'});
    QList<AutoTapPermanent> board;
    board.reserve(520);

    for (int i = 1; i <= 500; ++i) {
        board.append(makeCreatureDork(i, "Saproling", {chooseOpt(wubrg)}));
    }
    for (int i = 0; i < 4; ++i) {
        board.append(makeBasic(1000 + i, "Plains", 'W'));
        board.append(makeBasic(1100 + i, "Island", 'U'));
        board.append(makeBasic(1200 + i, "Swamp", 'B'));
        board.append(makeBasic(1300 + i, "Mountain", 'R'));
        board.append(makeBasic(1400 + i, "Forest", 'G'));
    }

    QElapsedTimer timer;
    timer.start();
    const AutoTapPlan plan = planAutoTap(cost("3 W U G"), {}, board);
    const qint64 elapsedMs = timer.elapsed();

    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(plan.steps.size(), 6);
    EXPECT_TRUE(plan.excess.isEmpty());
    // Must tap lands, NOT the 500 creature tokens
    for (const AutoTapStep &step : plan.steps) {
        EXPECT_GE(step.cardId, 1000);
    }
    EXPECT_LT(elapsedMs, 50);
}

TEST(AutoTapTest, DrawbackKeywordsAndSorcerySpeedPreferences)
{
    // DrawbackScore avoided when costless option exists
    AutoTapOption freeG = fixedOpt(pool(0, 0, 0, 0, 1, 0), 0);
    AutoTapOption exertG = fixedOpt(pool(0, 0, 0, 0, 1, 0), 1);
    exertG.drawbackScore = 10;
    const AutoTapPermanent exertLand = makeLand(1, "Exert Land", {exertG});
    const AutoTapPermanent forest = makeBasic(2, "Forest", 'G');
    const AutoTapPlan pDrawback = planAutoTap(cost("G"), {}, {exertLand, forest});
    ASSERT_TRUE(pDrawback.feasible);
    EXPECT_EQ(tappedIds(pDrawback), (QList<int>{2}));

    // Useful keyword preferred over plain basic
    AutoTapOption hasteG = fixedOpt(pool(0, 0, 0, 0, 1, 0));
    hasteG.grantsUsefulKeyword = true;
    const AutoTapPermanent hasteLand = makeLand(3, "Haste Land", {hasteG});
    const AutoTapPlan pUsefulKw = planAutoTap(cost("G"), {}, {forest, hasteLand});
    ASSERT_TRUE(pUsefulKw.feasible);
    EXPECT_EQ(tappedIds(pUsefulKw), (QList<int>{3}));

    // Unused keyword avoided when plain basic exists
    AutoTapOption unusedKwG = fixedOpt(pool(0, 0, 0, 0, 1, 0));
    unusedKwG.grantsUnusedKeyword = true;
    const AutoTapPermanent unusedKwLand = makeLand(4, "Unused KW Land", {unusedKwG});
    const AutoTapPlan pUnusedKw = planAutoTap(cost("G"), {}, {unusedKwLand, forest});
    ASSERT_TRUE(pUnusedKw.feasible);
    EXPECT_EQ(tappedIds(pUnusedKw), (QList<int>{2}));

    // Sorcery-speed-only source tapped before instant-speed basic
    AutoTapOption sorcG = fixedOpt(pool(0, 0, 0, 0, 1, 0));
    sorcG.sorcerySpeedOnly = true;
    const AutoTapPermanent sorcLand = makeLand(5, "Sorcery Land", {sorcG});
    const AutoTapPlan pSorc = planAutoTap(cost("G"), {}, {forest, sorcLand});
    ASSERT_TRUE(pSorc.feasible);
    EXPECT_EQ(tappedIds(pSorc), (QList<int>{5}));
}

TEST(AutoTapTest, FloatingRemainingColorSpaceAndExcessAvoidance)
{
    // Floating {2W, 1U} in temporary for {1}: spends 1W to keep {1W, 1U} (2 colors)
    AutoTapFloating fl;
    fl.temporary = pool(2, 1, 0, 0, 0, 0);
    const AutoTapPlan pKeepColors = planAutoTap(cost("1"), fl, {});
    ASSERT_TRUE(pKeepColors.feasible);
    EXPECT_EQ(pKeepColors.spend, pool(1, 0, 0, 0, 0, 0));

    // Floating 1W + Sol Ring {C}{C} for {2}: taps Sol Ring for 0 excess instead of 1W + Sol Ring (1 excess)
    AutoTapPermanent solRing;
    solRing.cardId = 1;
    solRing.cardName = "Sol Ring";
    solRing.options = {fixedOpt(pool(0, 0, 0, 0, 0, 2))};
    AutoTapFloating fl1W;
    fl1W.temporary = pool(1, 0, 0, 0, 0, 0);
    const AutoTapPlan pNoOvershoot = planAutoTap(cost("2"), fl1W, {solRing});
    ASSERT_TRUE(pNoOvershoot.feasible);
    EXPECT_EQ(tappedIds(pNoOvershoot), (QList<int>{1}));
    EXPECT_EQ(pNoOvershoot.spend, pool(0, 0, 0, 0, 0, 2));
    EXPECT_TRUE(pNoOvershoot.excess.isEmpty());
}

TEST(AutoTapTest, ManaConversionRestrictionAndCombinedLifeGuardrail)
{
    const AutoTapPermanent forest = makeBasic(1, "Forest", 'G');
    const AutoTapPermanent island = makeBasic(2, "Island", 'U');

    // G<-U: Green mana can only be spent as Blue
    const auto convOpt = ManaConversion::parse("Green<-Blue");
    ASSERT_TRUE(convOpt.has_value());
    EXPECT_FALSE(planAutoTap(cost("G"), {}, {forest}, *convOpt).feasible);
    const AutoTapPlan pBlue = planAutoTap(cost("U"), {}, {forest}, *convOpt);
    ASSERT_TRUE(pBlue.feasible);
    EXPECT_EQ(pBlue.spend, pool(0, 0, 0, 0, 1, 0));

    // Combined PayLife<2> + Phyrexian {W/P}: at 3 life without white mana, 2+2=4 > 3 -> infeasible;
    // with Plains available, taps Plains and pays only PayLife<2> (2 <= 3) -> feasible
    EXPECT_FALSE(planAutoTap(cost("WP PayLife<2>"), {}, {island}, {}, 3, true).feasible);
    const AutoTapPermanent plains = makeBasic(3, "Plains", 'W');
    const AutoTapPlan pCombined = planAutoTap(cost("WP PayLife<2>"), {}, {plains}, {}, 3, true);
    ASSERT_TRUE(pCombined.feasible);
    EXPECT_EQ(pCombined.life, 2);
    EXPECT_EQ(tappedIds(pCombined), (QList<int>{3}));
}

TEST(AutoTapTest, CantPayLifeBlocksPayLifeAndPhyrexianLifeButAllowsManaAndPainlandDamage)
{
    const AutoTapPermanent plains = makeBasic(1, "Plains", 'W');
    const AutoTapPermanent island = makeBasic(2, "Island", 'U');
    const AutoTapPermanent adarkar = makePainland(3, "Adarkar Wastes", 'W', 'U');

    // maxPayableLife = 0 blocks PayLife<1>
    EXPECT_FALSE(planAutoTap(cost("W PayLife<1>"), {}, {plains}, {}, 40, true, true, 0).feasible);

    // maxPayableLife = 0 blocks paying 2 life for {W/P} when no {W} mana exists
    EXPECT_FALSE(planAutoTap(cost("WP"), {}, {island}, {}, 40, true, true, 0).feasible);

    // maxPayableLife = 0 still allows paying {W/P} with mana
    const AutoTapPlan manaPhyr = planAutoTap(cost("WP"), {}, {plains}, {}, 40, true, true, 0);
    ASSERT_TRUE(manaPhyr.feasible);
    EXPECT_EQ(manaPhyr.life, 0);
    EXPECT_EQ(tappedIds(manaPhyr), (QList<int>{1}));

    // maxPayableLife = 0 still allows damage-based painlands (damage != life payment)
    const AutoTapPlan painPlan = planAutoTap(cost("W U"), {}, {adarkar, plains}, {}, 40, true, true, 0);
    ASSERT_TRUE(painPlan.feasible);
    EXPECT_EQ(painPlan.life, 0);
    EXPECT_EQ(painPlan.tapLifeLoss, 1);
    EXPECT_EQ(tappedIds(painPlan), (QList<int>{1, 3}));
}

TEST(AutoTapTest, SnowExcessAccountingSpendsSnowMana)
{
    const AutoTapPermanent snowIsland = makeBasic(1, "Snow-Covered Island", 'U', /*isSnow=*/true);
    AutoTapPermanent solRing;
    solRing.cardId = 2;
    solRing.cardName = "Sol Ring";
    solRing.isLand = false;
    solRing.options = {fixedOpt(pool(0, 0, 0, 0, 0, 2))};

    const AutoTapPlan plan = planAutoTap(cost("1 S"), {}, {snowIsland, solRing});
    ASSERT_TRUE(plan.feasible);
    EXPECT_EQ(tappedIds(plan), (QList<int>{1, 2}));
    EXPECT_EQ(plan.spend, pool(0, 1, 0, 0, 0, 1));
    EXPECT_EQ(plan.excess, pool(0, 0, 0, 0, 0, 1));
    EXPECT_TRUE(plan.warnings.contains("Leaves 1C floating"));
    for (const QString &w : plan.warnings) {
        EXPECT_FALSE(w.contains("snow", Qt::CaseInsensitive)) << w.toStdString();
    }
    EXPECT_TRUE(checkPayment(cost("1 S"), pool(0, 1, 0, 0, 0, 2), {plan.spend, plan.life}, {}).isEmpty());
}
