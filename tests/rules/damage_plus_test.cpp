/** @file damage_plus_test.cpp
 *  @brief DAMAGE-AMOUNT: `ReplaceCount$DamageAmount/Plus.N` and "less than its power becomes its power" lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &line, const QString &value, const QString &x = {})
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("DBReplace", "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ " + value);
    if (!x.isEmpty()) {
        face.svars.insert("X", x);
    }
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const char *kRaise = "Event$ DamageDone | ActiveZones$ Battlefield | DamageAmount$ LTX | ValidSource$ "
                     "Card.RedSource+YouCtrl | IsCombat$ False | ValidTarget$ Opponent | ReplaceWith$ DBReplace";
const char *kPlus = "Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.RedSource+Other+YouCtrl | "
                    "ValidTarget$ Permanent,Player | ReplaceWith$ DBReplace";
} // namespace

TEST(DamagePlus, RaiseToTheHoldersPower)
{
    const ReplacementSpec spec = parse(kRaise, "X", "Count$CardPower");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::RaiseToPower);
    EXPECT_TRUE(spec.damageAmount().filter.nonCombatOnly);
    EXPECT_TRUE(spec.damageAmount().filter.targetOpponent);
}

TEST(DamagePlus, OtherBoundsStayUnsupported)
{
    EXPECT_EQ(parse(kRaise, "X", "Count$CardToughness").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(kRaise, "ReplaceCount$DamageAmount/Twice", "Count$CardPower").kind, ReplacementSpec::Unsupported);
}

TEST(DamagePlus, AddsALiteralAmount)
{
    const ReplacementSpec direct = parse(kPlus, "ReplaceCount$DamageAmount/Plus.1");
    ASSERT_EQ(direct.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(direct.damageAmount().mode, ReplacementSpec::DamageAmount::Plus);
    EXPECT_EQ(direct.damageAmount().amount, 1);
    EXPECT_EQ(parse(kPlus, "X", "ReplaceCount$DamageAmount/Plus.2").damageAmount().amount, 2);
    EXPECT_EQ(parse(kPlus, "X", "ReplaceCount$DamageAmount/Plus.Y").kind, ReplacementSpec::Unsupported);
}
