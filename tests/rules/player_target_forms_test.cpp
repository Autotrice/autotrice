/** @file player_target_forms_test.cpp
 *  @brief PLAYER-TARGET-FORMS: more player spellings in `Defined$`, `ValidTgts$`, `Choices$` and `ValidTarget$`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using rules::PlayerSpec;
using rules::TargetSpec;

namespace
{
QStringList check(const char *text)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(text), false, nullptr, {}, false);
}
} // namespace

TEST(PlayerTargetFormsTest, PlayerEnchantedByIsTheEnchantedPlayer)
{
    EXPECT_EQ(PlayerSpec::parse("Player.EnchantedBy").kind, PlayerSpec::Kind::EnchantedPlayer);
    EXPECT_EQ(PlayerSpec::parse("Player.controlsPermanent.EnchantedBy").kind, PlayerSpec::Kind::Unsupported);
    EXPECT_EQ(check("DB$ Mill | Defined$ Player.EnchantedBy | NumCards$ 2"), QStringList{});
}

TEST(PlayerTargetFormsTest, PlayerOtherIsASupportedDefinedPlayer)
{
    EXPECT_EQ(check("DB$ Draw | Defined$ Player.Other | NumCards$ 1"), QStringList{});
    EXPECT_EQ(check("DB$ LoseLife | Defined$ Player.Other | LifeAmount$ 1"), QStringList{});
}

TEST(PlayerTargetFormsTest, PlayerOtherTargetsOpponents)
{
    const TargetSpec spec = TargetSpec::parse("Player.Other");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::OpponentsOnly);
    EXPECT_FALSE(spec.activeOnly);
}

TEST(PlayerTargetFormsTest, OpponentWhoseTurnItIs)
{
    const TargetSpec spec = TargetSpec::parse("Player.Opponent+Active");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::OpponentsOnly);
    EXPECT_TRUE(spec.activeOnly);
    // A broader player term in the same list lifts the restriction.
    EXPECT_FALSE(TargetSpec::parse("Player.Opponent+Active,Player").activeOnly);
    EXPECT_FALSE(TargetSpec::parse("Opponent,Player.Opponent+Active").activeOnly);
}

TEST(PlayerTargetFormsTest, OtherPlayerQualifiersStayUnsupported)
{
    for (const char *form : {"Player.!CardOwner", "Player.LostLifeThisTurn", "Opponent.IsCorrupted"}) {
        EXPECT_FALSE(TargetSpec::parse(form).isSupported()) << form;
    }
}

TEST(PlayerTargetFormsTest, ChoosePlayerAcceptsEverySpellingOfOpponents)
{
    for (const char *choices : {"Opponent", "Player.Opponent", "Player.Other", "Player"}) {
        const QByteArray text = QByteArray("DB$ ChoosePlayer | Defined$ You | Choices$ ") + choices;
        EXPECT_EQ(check(text.constData()), QStringList{}) << choices;
    }
    EXPECT_EQ(check("DB$ ChoosePlayer | Defined$ You | Choices$ Player.Active"),
              QStringList{"valid:ChoosePlayer.Player.Active"});
}
