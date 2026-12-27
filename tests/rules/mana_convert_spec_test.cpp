/** @file mana_convert_spec_test.cpp
 *  @brief MANA-CONVERT: `S:Mode$ ManaConvert` lines and payments with mana spent as though it were another kind.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/mana_convert_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

ManaPool pool(int w, int u, int b, int r, int g, int c)
{
    ManaPool p;
    const int amounts[] = {w, u, b, r, g, c};
    for (int i = 0; i < ManaPool::TypeCount; ++i) {
        p.at(i) = amounts[i];
    }
    return p;
}

ManaConvertStatic convert(const QString &rest)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Artifact\nS:Mode$ ManaConvert | ") + rest);
    return script.faces.isEmpty() || script.faces[0].statics.isEmpty()
               ? ManaConvertStatic()
               : ManaConvertStatic::parse(script.faces[0].statics[0]);
}

ManaConversion conversion(const char *text)
{
    const std::optional<ManaConversion> parsed = ManaConversion::parse(QString::fromLatin1(text));
    EXPECT_TRUE(parsed.has_value()) << text;
    return parsed.value_or(ManaConversion());
}

PaymentPlan plan(const char *cost, const ManaPool &from, const ManaConversion &how)
{
    return planPayment(Cost::parse(QString::fromLatin1(cost)), from, 0, {}, how);
}

PaymentChoice spend(const ManaPool &mana)
{
    PaymentChoice choice;
    choice.spend = mana;
    return choice;
}

} // namespace

TEST(ManaConvertSpec, ReadsTheLinesInUse)
{
    const ManaConvertStatic everyone = convert("ManaConversion$ AnyType->AnyColor");
    ASSERT_TRUE(everyone.isSupported()) << everyone.reasons.join(' ').toStdString();
    EXPECT_FALSE(everyone.youOnly);
    EXPECT_TRUE(everyone.specialCosts);

    const ManaConvertStatic you = convert("ValidPlayer$ You | ManaConversion$ White->Red");
    ASSERT_TRUE(you.isSupported());
    EXPECT_TRUE(you.youOnly);
    EXPECT_TRUE(you.conversion.pays(0, 3));
    EXPECT_FALSE(you.conversion.pays(3, 0));

    const ManaConvertStatic spells = convert("ValidPlayer$ You | ValidCard$ Creature.YouCtrl | ValidSA$ Spell | "
                                             "ManaConversion$ AnyType->AnyType");
    ASSERT_TRUE(spells.isSupported());
    EXPECT_TRUE(spells.spells);
    EXPECT_FALSE(spells.activated);
    EXPECT_TRUE(spells.conversion.pays(4, 5));

    const ManaConvertStatic abilities = convert("ValidPlayer$ You | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
                                                "ValidSA$ Activated | ManaConversion$ AnyType->AnyColor");
    ASSERT_TRUE(abilities.isSupported()) << abilities.reasons.join(' ').toStdString();
    EXPECT_FALSE(abilities.spells);
    EXPECT_TRUE(abilities.activated);

    EXPECT_TRUE(convert("ValidPlayer$ You | ValidCard$ Case.YouCtrl | ValidSA$ Spell,Activated | ManaConversion$ "
                        "AnyType->AnyColor")
                    .isSupported());
    // A conspiracy in the command zone is hosted there: the zone is read.
    const ManaConvertStatic conspiracy =
        convert("ValidPlayer$ You | EffectZone$ Command | ManaConversion$ AnyType->AnyColor");
    EXPECT_TRUE(conspiracy.isSupported());
}

TEST(ManaConvertSpec, RefusesWhatItDoesNotRead)
{
    for (const char *line : {"ManaConversion$ AnyType->Purple", "ValidPlayer$ You",
                             "ValidPlayer$ Opponent | ManaConversion$ AnyType->AnyColor",
                             // #2151 reads a command-zone host (a conspiracy); a graveyard host stays manual.
                             "ValidPlayer$ You | EffectZone$ Graveyard | ManaConversion$ AnyType->AnyColor",
                             "ValidSA$ Triggered | ManaConversion$ AnyType->AnyColor",
                             "Optional$ True | ManaConversion$ AnyType->AnyColor"}) {
        EXPECT_FALSE(convert(QString::fromLatin1(line)).isSupported()) << line;
    }
}

TEST(ManaConvertSpec, DawnReadsTheOnlyAsWord)
{
    // Celestial Dawn: white may pay any colour, every other type only as colourless.
    const ManaConvertStatic dawn = convert("ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C");
    ASSERT_TRUE(dawn.isSupported()) << dawn.reasons.join(' ').toStdString();
    EXPECT_TRUE(dawn.restricts);
    EXPECT_FALSE(dawn.conversion.isIdentity());
    EXPECT_TRUE(dawn.conversion.pays(0, 3)) << "white as red";
    EXPECT_TRUE(dawn.conversion.pays(0, 0)) << "white still as white";
    EXPECT_TRUE(dawn.conversion.pays(2, 5)) << "black as colourless";
    EXPECT_FALSE(dawn.conversion.pays(2, 2)) << "black is spent only as colourless";
    EXPECT_FALSE(dawn.conversion.pays(2, 3)) << "not as red";
    EXPECT_EQ(plan("U", pool(0, 0, 1, 0, 0, 0), dawn.conversion).status, PaymentPlan::Insufficient);
    EXPECT_EQ(plan("C", pool(0, 0, 1, 0, 0, 0), dawn.conversion).status, PaymentPlan::Forced);
    EXPECT_EQ(plan("R", pool(1, 0, 0, 0, 0, 0), dawn.conversion).status, PaymentPlan::Forced);
}

TEST(ManaConvertSpec, YouDontOwnBoundsTheCard)
{
    const ManaConvertStatic drake = convert("ValidPlayer$ You | ValidCard$ Card.YouDontOwn+YouCtrl | ValidSA$ "
                                            "Spell,Activated | ManaConversion$ AnyType->AnyColor");
    ASSERT_TRUE(drake.isSupported()) << drake.reasons.join(' ').toStdString();
    EXPECT_TRUE(drake.notOwned);
    SpendPurpose spell;
    spell.kind = SpendPurpose::Spell;
    CardFacts facts;
    facts.youControl = true;
    facts.ownerKnown = true;
    facts.youOwn = false;
    spell.facts = facts;
    EXPECT_EQ(drake.covers(spell, true), Match::Yes);
    facts.youOwn = true;
    spell.facts = facts;
    EXPECT_EQ(drake.covers(spell, true), Match::No);
    facts.ownerKnown = false; // on a battlefield the owner is not tracked: no guess
    spell.facts = facts;
    EXPECT_EQ(drake.covers(spell, true), Match::Unknown);
}

TEST(ManaConvertSpec, AnUnreadLineStillRulesOutWhatItsValidSaExcludes)
{
    SpendPurpose spell;
    spell.kind = SpendPurpose::Spell;
    SpendPurpose ability;
    ability.kind = SpendPurpose::Ability;
    ability.onBattlefield = true;
    const ManaConvertStatic unread =
        convert("ValidCard$ Card.Bogus | ValidSA$ Spell | ManaConversion$ AnyType->AnyColor");
    ASSERT_FALSE(unread.isSupported());
    EXPECT_EQ(unread.covers(ability, true), Match::No);
    EXPECT_EQ(unread.covers(spell, true), Match::Unknown);
    // A ValidSA$ word or another parameter that was not read could cover more.
    EXPECT_EQ(convert("ValidSA$ Triggered | ManaConversion$ AnyType->AnyColor").covers(ability, true), Match::Unknown);
    EXPECT_EQ(convert("ValidSA$ Spell,Triggered | ManaConversion$ AnyType->AnyColor").covers(ability, true),
              Match::Unknown);
    EXPECT_EQ(convert("ValidSA$ Spell | Optional$ True | ManaConversion$ AnyType->AnyColor").covers(ability, true),
              Match::Unknown);
}

TEST(ManaConvertSpec, CardSupportFollows)
{
    auto reasonsOf = [](const char *line) {
        const CardScript script = CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:3\nTypes:Artifact\nS:Mode$ ManaConvert | ") + QLatin1String(line));
        return checkSupport(script.faces.at(0)).vetoReasons;
    };
    EXPECT_TRUE(reasonsOf("ValidPlayer$ You | ManaConversion$ White->Red").isEmpty());
    EXPECT_TRUE(reasonsOf("ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C").isEmpty());
    EXPECT_TRUE(reasonsOf("ValidPlayer$ You | ValidCard$ Card.YouDontOwn+YouCtrl | ValidSA$ Spell | ManaConversion$ "
                          "AnyType->AnyColor")
                    .isEmpty());
}

TEST(ManaConvertPayment, AnyColorPaysColorsButNotColorless)
{
    const ManaConversion any = conversion("AnyType->AnyColor");
    const PaymentPlan red = plan("R R", pool(0, 1, 0, 0, 0, 1), any);
    ASSERT_EQ(red.status, PaymentPlan::Forced);
    EXPECT_EQ(red.payment.spend, pool(0, 1, 0, 0, 0, 1)) << "the mana spent keeps its own type";
    const PaymentPlan colorless = plan("C", pool(0, 2, 0, 0, 0, 0), any);
    EXPECT_EQ(colorless.status, PaymentPlan::Insufficient);
    EXPECT_EQ(colorless.shortfall, 1);
    EXPECT_EQ(colorless.reasons, QStringList("short:C"));
    EXPECT_EQ(plan("C", pool(0, 2, 0, 0, 0, 0), conversion("AnyType->AnyType")).status, PaymentPlan::Forced);
}

TEST(ManaConvertPayment, KeepsTheOnlyColorlessForTheColorlessPip)
{
    // {C}{R} from {C}{C}{G}: one {C} must pay the {C} pip; the {R} is the other {C} or the {G}, so the player picks.
    const ManaConversion any = conversion("AnyType->AnyColor");
    EXPECT_EQ(plan("C R", pool(0, 0, 0, 0, 1, 2), any).status, PaymentPlan::NeedsChoice);
    const PaymentPlan one = plan("C R", pool(0, 0, 0, 0, 2, 1), any);
    ASSERT_EQ(one.status, PaymentPlan::Forced);
    EXPECT_EQ(one.payment.spend, pool(0, 0, 0, 0, 1, 1));
    EXPECT_EQ(plan("C C R", pool(0, 0, 0, 0, 2, 1), any).shortfall, 1);
}

TEST(ManaConvertPayment, OneColorForms)
{
    const ManaConversion glasses = conversion("White->Red");
    EXPECT_EQ(plan("R", pool(1, 0, 0, 0, 0, 0), glasses).status, PaymentPlan::Forced);
    EXPECT_EQ(plan("R", pool(0, 1, 0, 0, 0, 0), glasses).status, PaymentPlan::Insufficient);
    EXPECT_EQ(plan("W", pool(0, 0, 0, 1, 0, 0), glasses).status, PaymentPlan::Insufficient) << "not the other way";
    EXPECT_EQ(plan("W R", pool(1, 0, 0, 0, 0, 0), glasses).shortfall, 1) << "one mana pays once";
}

TEST(ManaConvertPayment, HybridAndPhyrexianStayTheirOwnQuestion)
{
    const ManaConversion any = conversion("AnyType->AnyColor");
    EXPECT_EQ(plan("WU", pool(0, 0, 0, 0, 1, 0), any).status, PaymentPlan::Forced);
    EXPECT_EQ(plan("RP", pool(0, 0, 0, 0, 1, 0), any).status, PaymentPlan::NeedsChoice) << "mana or life";
}

TEST(ManaConvertPayment, ACheckedPaymentAgreesWithThePlan)
{
    const ManaConversion any = conversion("AnyType->AnyColor");
    const ManaPool have = pool(0, 1, 0, 0, 1, 0);
    const PaymentChoice green = spend(pool(0, 0, 0, 0, 1, 0));
    EXPECT_TRUE(checkPayment(Cost::parse("R"), have, green).startsWith("wrong colour"));
    EXPECT_EQ(checkPayment(Cost::parse("R"), have, green, any), QString());
    EXPECT_TRUE(checkPayment(Cost::parse("C"), have, green, any).startsWith("wrong colour"));
    EXPECT_TRUE(checkPayment(Cost::parse("R"), have, spend(have), any).startsWith("overpaid"));
}

TEST(ManaConvertPayment, ConvokedCreaturesPayOnlyAsThemselves)
{
    ManaConversion any = conversion("AnyType->AnyColor");
    any.literal.at(4) = 1; // a green creature
    EXPECT_EQ(plan("R", pool(0, 0, 0, 0, 1, 0), any).status, PaymentPlan::Insufficient);
    EXPECT_EQ(plan("1 R", pool(0, 1, 0, 0, 1, 0), any).status, PaymentPlan::Forced);
    EXPECT_EQ(plan("W R", pool(0, 1, 0, 0, 1, 0), any).status, PaymentPlan::Insufficient);
}

TEST(ManaConvertPayment, ConvokedColourlessCreatureCannotPayColourlessPip)
{
    ManaConversion any = conversion("AnyType->AnyColor");
    any.literal.at(5) = 1; // a colourless creature
    EXPECT_EQ(plan("C", pool(0, 0, 0, 0, 0, 1), any).status, PaymentPlan::Insufficient);
    EXPECT_EQ(plan("1", pool(0, 0, 0, 0, 0, 1), any).status, PaymentPlan::Forced);
}

TEST(ManaConvertPayment, ConvertingPlanAndCheckAgreeOnARealColourlessUnitPayingThePip)
{
    // A real {C} plus a convoked colourless unit, under a non-identity conversion: the real unit pays the {C} pip and
    // the creature's unit is held back, so the forced payment {C:1} is one checkPayment() accepts (it attributes the
    // spend to the real unit first, as the planner does).
    ManaConversion any = conversion("AnyType->AnyColor");
    any.literal.at(5) = 1;
    const ManaPool have = pool(0, 0, 0, 0, 0, 2);
    const PaymentPlan forced = plan("C", have, any);
    ASSERT_EQ(forced.status, PaymentPlan::Forced);
    EXPECT_EQ(forced.payment.spend, pool(0, 0, 0, 0, 0, 1));
    EXPECT_EQ(checkPayment(Cost::parse("C"), have, forced.payment, any), QString());
    // The creature's unit alone cannot pay the pip: spending both units is overpaid, and with no real unit it is short.
    EXPECT_TRUE(checkPayment(Cost::parse("C"), have, spend(have), any).startsWith("overpaid"));
    EXPECT_TRUE(checkPayment(Cost::parse("C"), pool(0, 0, 0, 0, 0, 1), spend(pool(0, 0, 0, 0, 0, 1)), any)
                    .startsWith("wrong colour"));
}

TEST(ManaConvertPayment, PlainConvokeKeepsTheChoiceOfWhatPaysGeneric)
{
    ManaConversion plainConvoke;    // convoke alone converts nothing: an identity conversion
    plainConvoke.literal.at(0) = 1; // a white creature
    plainConvoke.literal.at(5) = 1; // a colourless creature
    ASSERT_TRUE(plainConvoke.isIdentity());
    // {1} with a white and a colourless unit in the pool: the caster picks which one pays, so it is not forced.
    EXPECT_EQ(plan("1", pool(1, 0, 0, 0, 0, 1), plainConvoke).status, PaymentPlan::NeedsChoice);
    // The colourless creature still can't pay a {C} pip.
    EXPECT_EQ(plan("C", pool(0, 0, 0, 0, 0, 1), plainConvoke).status, PaymentPlan::Insufficient);
    // Two {C} units, one of them the creature: only the creature's unit is held back from the pip, not every {C} in
    // the pool, so the real colourless mana pays it.
    EXPECT_EQ(plan("C", pool(0, 0, 0, 0, 0, 2), plainConvoke).status, PaymentPlan::Forced);
    // The planner and checkPayment() read the {C} rule the same way: the forced payment for {1}{C} (the real {C} pays
    // the pip, the creature's unit the {1}) is one checkPayment() accepts, and the creature's unit alone on the pip
    // is not.
    const PaymentPlan both = plan("1 C", pool(0, 0, 0, 0, 0, 2), plainConvoke);
    ASSERT_EQ(both.status, PaymentPlan::Forced);
    EXPECT_EQ(both.payment.spend, pool(0, 0, 0, 0, 0, 2));
    EXPECT_EQ(checkPayment(both.effectiveCost, pool(0, 0, 0, 0, 0, 2), both.payment, plainConvoke), QString());
    EXPECT_TRUE(checkPayment(Cost::parse(QStringLiteral("C")), pool(0, 0, 0, 0, 0, 1), spend(pool(0, 0, 0, 0, 0, 1)),
                             plainConvoke)
                    .startsWith(QStringLiteral("wrong colour")));
    // The bare {C} with a real {C} and the creature's unit in the pool: the real {C} pays the pip, and checkPayment()
    // accepts the plan's own spend rather than reading its one unit as the creature's.
    const PaymentPlan bare = plan("C", pool(0, 0, 0, 0, 0, 2), plainConvoke);
    ASSERT_EQ(bare.status, PaymentPlan::Forced);
    EXPECT_EQ(bare.payment.spend, pool(0, 0, 0, 0, 0, 1));
    EXPECT_EQ(checkPayment(bare.effectiveCost, pool(0, 0, 0, 0, 0, 2), bare.payment, plainConvoke), QString());
}

TEST(ManaConvertPayment, NoConversionChangesNothing)
{
    EXPECT_TRUE(ManaConversion().isIdentity());
    EXPECT_TRUE(conversion("White->White").isIdentity());
    EXPECT_EQ(plan("R", pool(0, 1, 0, 0, 0, 0), {}).status, PaymentPlan::Insufficient);
}
