/** @file damage_amount_forms_rules_test.cpp
 *  @brief DAMAGE-AMOUNTS: `ReplaceCount$DamageAmount/Thrice`, `/Minus.N` and the `ReplaceDamage` prevention forms
 *         `/HalfUp` and "prevent all but N" (`/Minus.N` as the prevented amount).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
using Mode = ReplacementSpec::DamageAmount::Mode;

const char *kLine = "Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | "
                    "ValidTarget$ Player,Permanent | ReplaceWith$ DBReplace";
const char *kPreventLine = "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | "
                           "ReplaceWith$ DBReplace | PreventionEffect$ True";

ReplacementSpec parseWith(const char *line, const QString &body, const QString &x = {})
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("DBReplace", body);
    if (!x.isEmpty()) {
        face.svars.insert("X", x);
    }
    return ReplacementSpec::parse(face, face.replacements[0]);
}

ReplacementSpec replaceEffect(const QString &value, const QString &x = {}, const char *line = kLine)
{
    return parseWith(line, "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ " + value, x);
}

ReplacementSpec replaceDamage(const QString &amount, const QString &x = {}, const char *line = kPreventLine)
{
    return parseWith(line, "DB$ ReplaceDamage | Amount$ " + amount, x);
}
} // namespace

TEST(DamageAmountForms, ThriceTriples)
{
    const ReplacementSpec spec = replaceEffect("X", "ReplaceCount$DamageAmount/Thrice");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, Mode::Triple);
    EXPECT_EQ(replaceEffect("ReplaceCount$DamageAmount/Thrice").damageAmount().mode, Mode::Triple);
}

TEST(DamageAmountForms, MinusNIsNotPrevention)
{
    const ReplacementSpec spec = replaceEffect("X", "ReplaceCount$DamageAmount/Minus.2");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, Mode::Minus);
    EXPECT_EQ(spec.damageAmount().amount, 2);
    EXPECT_EQ(replaceEffect("X", "ReplaceCount$DamageAmount/Minus.0").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(replaceEffect("X", "ReplaceCount$DamageAmount/Minus.Y").kind, ReplacementSpec::Unsupported);
    // With `PreventionEffect$ True` a ReplaceEffect body is still refused.
    EXPECT_EQ(replaceEffect("X", "ReplaceCount$DamageAmount/Minus.1", kPreventLine).kind, ReplacementSpec::Unsupported);
}

TEST(DamageAmountForms, HalfUpIsPrevention)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(kPreventLine));
    face.svars.insert("DBReplace", "DB$ ReplaceDamage | Amount$ ShieldAmount");
    face.svars.insert("ShieldAmount", "ReplaceCount$DamageAmount/HalfUp");
    const ReplacementSpec real = ReplacementSpec::parse(face, face.replacements[0]);
    ASSERT_EQ(real.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(real.damageAmount().mode, Mode::HalfUp);
    // Without `PreventionEffect$ True` the line is not a prevention and stays manual.
    const char *plain = "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DBReplace";
    CardFace noPrevention = face;
    noPrevention.replacements = {ScriptAbility::parse(plain)};
    EXPECT_EQ(ReplacementSpec::parse(noPrevention, noPrevention.replacements[0]).kind, ReplacementSpec::Unsupported);
}

TEST(DamageAmountForms, AllButNKeepsN)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(kPreventLine));
    face.svars.insert("DBReplace", "DB$ ReplaceDamage | Amount$ ShieldAmount");
    face.svars.insert("ShieldAmount", "ReplaceCount$DamageAmount/Minus.1");
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, Mode::PreventAllButN);
    EXPECT_EQ(spec.damageAmount().amount, 1);
}

TEST(DamageAmountForms, OtherShapesStayManual)
{
    // HalfDown is a prevention too (t5b-repl-prevent-filters); a count the SVars resolve is read; a literal is.
    const ReplacementSpec halfDown = replaceDamage("X", "ReplaceCount$DamageAmount/HalfDown");
    ASSERT_EQ(halfDown.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(halfDown.damageAmount().mode, Mode::HalfDown);
    const ReplacementSpec counted = replaceDamage("X", "Number$3");
    ASSERT_EQ(counted.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(counted.damageAmount().mode, Mode::PreventN);
    EXPECT_EQ(counted.damageAmount().amountVar, QStringLiteral("X"));
    EXPECT_EQ(replaceEffect("X", "ReplaceCount$DamageAmount/HalfUp").kind, ReplacementSpec::Unsupported);
    const ReplacementSpec literal = replaceDamage("2");
    ASSERT_EQ(literal.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(literal.damageAmount().mode, Mode::PreventN);
    EXPECT_EQ(literal.damageAmount().amount, 2);
}
