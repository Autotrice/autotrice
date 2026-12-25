/** @file life_static_test.cpp
 *  @brief LifeStatic parsing and the support check for life locks and `AddType$ ChosenType`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using rules::LifePayment;
using rules::LifeStatic;
using rules::ScriptAbility;

TEST(LifeStaticTest, ReadsWhoAndWhich)
{
    const auto change = LifeStatic::parse(ScriptAbility::parse("Mode$ CantChangeLife | ValidPlayer$ You"));
    EXPECT_TRUE(change.supported());
    EXPECT_TRUE(change.stopsGain && change.stopsLoss);
    EXPECT_EQ(change.players, LifeStatic::You);
    const auto gain = LifeStatic::parse(ScriptAbility::parse("Mode$ CantGainLife | ValidPlayer$ Player"));
    EXPECT_TRUE(gain.supported() && gain.stopsGain && !gain.stopsLoss);
    EXPECT_EQ(gain.players, LifeStatic::Everyone);
    // An Effect's static reads the players the Effect remembered; a printed line has none, so it stays manual.
    const auto remembered =
        LifeStatic::parse(ScriptAbility::parse("Mode$ CantGainLife | ValidPlayer$ Player.IsRemembered"));
    EXPECT_TRUE(remembered.supported() && remembered.rememberedPlayer);
    const rules::CardScript printed = rules::CardScript::parse(
        "Name:Test\nManaCost:1\nTypes:Enchantment\nS:Mode$ CantGainLife | ValidPlayer$ Player.IsRemembered\n");
    EXPECT_TRUE(rules::checkSupport(printed.faces[0]).vetoed);
    EXPECT_FALSE(LifeStatic::parse(ScriptAbility::parse("Mode$ CantAttack")).present);
}

TEST(LifeStaticTest, CantPayLifeJudgesTheCauseOfThePayment)
{
    // Karn's Sylex names activated abilities that are not mana abilities: a mana ability's life cost is not it.
    const LifeStatic sylex = LifeStatic::parse(
        ScriptAbility::parse("Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Activated.!ManaAbility | "
                             "ForCost$ True"));
    ASSERT_TRUE(sylex.supported()) << sylex.reasons.join(',').toStdString();
    EXPECT_FALSE(sylex.stopsPayment(LifePayment::ManaAbility));
    EXPECT_TRUE(sylex.stopsPayment(LifePayment::Activated));
    EXPECT_FALSE(sylex.stopsPayment(LifePayment::Spell));
    // Paying life to have a land enter untapped is no cost at all.
    EXPECT_FALSE(sylex.stopsPayment(LifePayment::NotACost));
    // A query that does not say what the life is for keeps the cautious answer.
    EXPECT_TRUE(sylex.stopsPayment(LifePayment::Any));

    const LifeStatic anyCost = LifeStatic::parse(
        ScriptAbility::parse("Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell,Activated | ForCost$ True"));
    ASSERT_TRUE(anyCost.supported()) << anyCost.reasons.join(',').toStdString();
    EXPECT_TRUE(anyCost.stopsPayment(LifePayment::Spell));
    EXPECT_TRUE(anyCost.stopsPayment(LifePayment::Activated));
    EXPECT_TRUE(anyCost.stopsPayment(LifePayment::ManaAbility)) << "a mana ability is an activated ability";
    EXPECT_FALSE(anyCost.stopsPayment(LifePayment::NotACost));
}

TEST(LifeStaticTest, CantPayLifeWithoutForCostStopsNothingTheServerPrices)
{
    // A CantPayLife that is not about costs stays manual, so it never stops a payment.
    const LifeStatic spec = LifeStatic::parse(
        ScriptAbility::parse("Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell | ForCost$ False"));
    EXPECT_FALSE(spec.supported());
    EXPECT_FALSE(spec.stopsPayment(LifePayment::Spell));
}

TEST(LifeStaticTest, ChosenTypeGrantIsRead)
{
    const auto grant =
        rules::TypeGrant::parse(ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType"));
    EXPECT_TRUE(grant.supported());
    EXPECT_TRUE(grant.chosenType);
    EXPECT_FALSE(
        rules::TypeGrant::parse(ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType2"))
            .supported());
}
