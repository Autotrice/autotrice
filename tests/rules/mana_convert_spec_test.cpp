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
}

TEST(ManaConvertSpec, RefusesWhatItDoesNotRead)
{
    const ManaConvertStatic dawn = convert("ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C");
    EXPECT_TRUE(dawn.present);
    EXPECT_FALSE(dawn.isSupported());
    EXPECT_TRUE(dawn.restricts);
    for (const char *line : {"ManaConversion$ AnyType->Purple", "ValidPlayer$ You",
                             "ValidPlayer$ Opponent | ManaConversion$ AnyType->AnyColor",
                             "ValidPlayer$ You | EffectZone$ Command | ManaConversion$ AnyType->AnyColor",
                             "ValidSA$ Triggered | ManaConversion$ AnyType->AnyColor",
                             "ValidCard$ Card.YouDontOwn+YouCtrl | ValidSA$ Spell | ManaConversion$ AnyType->AnyColor",
                             "Optional$ True | ManaConversion$ AnyType->AnyColor"}) {
        EXPECT_FALSE(convert(QString::fromLatin1(line)).isSupported()) << line;
    }
}

TEST(ManaConvertSpec, AnUnreadLineStillRulesOutWhatItsValidSaExcludes)
{
    SpendPurpose spell;
    spell.kind = SpendPurpose::Spell;
    SpendPurpose ability;
    ability.kind = SpendPurpose::Ability;
    ability.onBattlefield = true;
    const ManaConvertStatic unread =
        convert("ValidCard$ Card.YouDontOwn+YouCtrl | ValidSA$ Spell | ManaConversion$ AnyType->AnyColor");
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
    const QStringList refused = reasonsOf("ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C");
    ASSERT_EQ(refused.size(), 1);
    EXPECT_TRUE(refused.first().startsWith("static:ManaConvert:conversion"));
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

TEST(ManaConvertPayment, NoConversionChangesNothing)
{
    EXPECT_TRUE(ManaConversion().isIdentity());
    EXPECT_TRUE(conversion("White->White").isIdentity());
    EXPECT_EQ(plan("R", pool(0, 1, 0, 0, 0, 0), {}).status, PaymentPlan::Insufficient);
}
