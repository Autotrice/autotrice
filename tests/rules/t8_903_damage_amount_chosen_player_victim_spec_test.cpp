/** @file t8_903_damage_amount_chosen_player_victim_spec_test.cpp
 *  @brief t8-903: a permanent's `Event$ DamageDone | ReplaceWith$` doubling line whose victim is the player the holder
 *         chose or a permanent that player controls (Sawhorn Nemesis).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
const char *kSawhorn = "Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | "
                       "ValidTarget$ Permanent.ChosenCtrl,Player.Chosen | ReplaceWith$ DmgTwice";

ReplacementSpec parseLine(const char *line)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("DmgTwice", "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X");
    face.svars.insert("X", "ReplaceCount$DamageAmount/Twice");
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(DamageAmountChosenPlayerVictim, SawhornNemesisLineIsSupportedAsDouble)
{
    const ReplacementSpec spec = parseLine(kSawhorn);
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount.mode, ReplacementSpec::DamageAmount::Double);
    EXPECT_TRUE(spec.damageAmount.filter.targetChosenPlayer);
    EXPECT_TRUE(spec.damageAmount.filter.targetChosenCtrl);
    EXPECT_FALSE(spec.damageAmount.filter.anyTarget);
}

TEST(DamageAmountChosenPlayerVictim, EitherHalfAloneIsSupported)
{
    const ReplacementSpec player = parseLine("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.Chosen | "
                                             "ReplaceWith$ DmgTwice");
    ASSERT_EQ(player.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(player.damageAmount.filter.targetChosenPlayer);
    EXPECT_FALSE(player.damageAmount.filter.targetChosenCtrl);
    const ReplacementSpec perm = parseLine("Event$ DamageDone | ActiveZones$ Battlefield | "
                                           "ValidTarget$ Permanent.ChosenCtrl | ReplaceWith$ DmgTwice");
    ASSERT_EQ(perm.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(perm.damageAmount.filter.targetChosenCtrl);
}

TEST(DamageAmountChosenPlayerVictim, OtherChosenVictimFormsStayUnsupported)
{
    EXPECT_EQ(parseLine("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.ChosenX | "
                        "ReplaceWith$ DmgTwice")
                  .kind,
              ReplacementSpec::Unsupported);
}
