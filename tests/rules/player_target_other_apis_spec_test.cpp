// M2-2: player targets on GainControl (mass take from a targeted player, `Player.!CardOwner`), CopyPermanent and other
// apis. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

TEST(PlayerTargetOtherApisSpecTest, GainControlMassTakeFromTargetedPlayer)
{
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 1 | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                          "NewController$ You"));
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 1 | ValidTgts$ Player | AllValid$ Land.ControlledBy Targeted | "
                          "NewController$ You"));
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 1 | ValidTgts$ Opponent | AllValid$ Artifact.ControlledBy "
                          "Targeted,Creature.ControlledBy Targeted | NewController$ You"));
    EXPECT_TRUE(supported("SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                          "NewController$ You | LoseControl$ EOT | Untap$ True | AddKWs$ Haste"));
    // #2306: the mass-take handler hands the matches to the targeted player when NewController$ names it.
    EXPECT_TRUE(supported("SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                          "NewController$ TargetedPlayer"));
    // RememberControlled$ is read by the mass-take handler: it remembers every permanent it moved.
    EXPECT_TRUE(supported("SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                          "RememberControlled$ True"));
}

TEST(PlayerTargetOtherApisSpecTest, GainControlMassTakeStillRefusedWhenUnreadable)
{
    // a card target with a mass take, a targeted selector with no target, a triggered selector, a second subject
    EXPECT_FALSE(supported("SP$ GainControl | ValidTgts$ Creature | AllValid$ Creature.TargetedPlayerCtrl"));
    EXPECT_FALSE(supported("SP$ GainControl | AllValid$ Creature.TargetedPlayerCtrl | NewController$ You"));
    EXPECT_FALSE(supported("SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature.TriggeredPlayerCtrl"));
    EXPECT_FALSE(supported("SP$ GainControl | ValidTgts$ Opponent | Defined$ Self | AllValid$ Creature"));
}

TEST(PlayerTargetOtherApisSpecTest, GainControlDefinedSelfToTargetedPlayerAlreadyWorks)
{
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Opponent"));
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Player"));
}

TEST(PlayerTargetOtherApisSpecTest, GainControlPlayerOtherThanOwnerIsSupported)
{
    // #2511: the target reader models "another player than the source card's owner" (Crown of Doom).
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Player.!CardOwner"));
    // A player who lost life this turn can be targeted too, but only in the plain player form.
    EXPECT_TRUE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Player.LostLifeThisTurn"));
    EXPECT_FALSE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Opponent.LostLifeThisTurn"));
    // A player property no target check models still keeps the line manual.
    EXPECT_FALSE(supported("AB$ GainControl | Cost$ 2 | Defined$ Self | ValidTgts$ Player.Bogus"));
}

TEST(PlayerTargetOtherApisSpecTest, CopyPermanentReadsTheTargetedPlayersPermanents)
{
    EXPECT_TRUE(supported("SP$ CopyPermanent | ValidTgts$ Player | Defined$ Valid Creature.TargetedPlayerCtrl"));
    EXPECT_FALSE(supported("SP$ CopyPermanent | ValidTgts$ Player | Defined$ Valid Creature.NotAProperty"));
}

TEST(PlayerTargetOtherApisSpecTest, OtherPlayerTargetFormsStayManual)
{
    // a permanent's counter on a player, a counter amount counted from the target's board, a mix of creatures and
    // players
    EXPECT_FALSE(supported("DB$ RemoveCounter | ValidTgts$ Player | CounterType$ P1P1 | CounterNum$ All"));
    EXPECT_FALSE(supported("AB$ PutCounter | Cost$ 1 | Defined$ Self | CounterType$ LOYALTY | CounterNum$ X | "
                           "ValidTgts$ Opponent"));
    EXPECT_FALSE(supported("SP$ Pump | ValidTgts$ Creature,Player | KW$ Flying"));
    EXPECT_FALSE(supported("SP$ Destroy | ValidTgts$ Creature,Player"));
    EXPECT_FALSE(supported("SP$ Counter | ValidTgts$ Player"));
}

TEST(PlayerTargetOtherApisSpecTest, RadCountersComeOffATargetedPlayer)
{
    // RAD is Forge's name for the radiation counter, a player counter kind like poison or energy.
    EXPECT_TRUE(supported("DB$ RemoveCounter | ValidTgts$ Player | CounterType$ RAD | CounterNum$ All"));
}
