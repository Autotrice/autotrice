// LIFE-MANA-SMALL: the support side of the long-tail Forge APIs Balance, BidLife, ChangeX, ChooseEvenOdd,
// DrainMana, ExchangeLifeVariant and ExchangePower. Each reads the parameters the real card scripts write and
// refuses the forms it cannot count or name. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

/// The support of the first checked line of a face (a trigger's Execute$ chain for APIs that read the trigger's
/// record).
AbilitySupport triggerSupport(const char *trigger, const char *chain)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral("\n") + QString::fromLatin1(chain);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(LifeManaSmall, BalanceSettlesLandsCreaturesPermanentsOrHands)
{
    EXPECT_TRUE(supported("Balance | Valid$ Land"));
    EXPECT_TRUE(supported("Balance | Valid$ Creature"));
    EXPECT_TRUE(supported("Balance | Valid$ Permanent"));
    EXPECT_TRUE(supported("Balance | Zone$ Hand"));
    // The full Balance chain: lands, then hands, then creatures.
    EXPECT_TRUE(supported("Balance | Valid$ Land | SubAbility$ DBHand",
                          "SVar:DBHand:DB$ Balance | Zone$ Hand | SubAbility$ DBCreature\n"
                          "SVar:DBCreature:DB$ Balance | Valid$ Creature\n"));
}

TEST(LifeManaSmall, BalanceRefusesAZoneOrSelectorItCannotCount)
{
    EXPECT_FALSE(supported("Balance | Zone$ Graveyard"));
    EXPECT_TRUE(reasons("Balance | Zone$ Graveyard").contains(QStringLiteral("param:Balance.Zone")));
    EXPECT_FALSE(supported("Balance | Valid$ Card.ControllerControlsIsland"));
    EXPECT_TRUE(
        reasons("Balance | Valid$ Card.ControllerControlsIsland").contains(QStringLiteral("valid:ControllerControlsIsland")));
}

TEST(LifeManaSmall, BidLifeReadsTheBidAndItsSubChain)
{
    const char *chain = "SVar:DBLose:DB$ LoseLife | Defined$ Player | LifeAmount$ 2\n";
    EXPECT_TRUE(supported("BidLife | ValidTgts$ Creature | StartBidding$ 0 | BidSubAbility$ DBLose", chain));
    EXPECT_TRUE(supported("BidLife | StartBidding$ Any | BidSubAbility$ DBLose", chain));
    // The bid's own chain is judged like a SubAbility chain.
    EXPECT_FALSE(supported("BidLife | StartBidding$ 0 | BidSubAbility$ DBBad", "SVar:DBBad:DB$ Subgame\n"));
    EXPECT_TRUE(reasons("BidLife | StartBidding$ 0 | BidSubAbility$ DBBad", "SVar:DBBad:DB$ Subgame\n")
                    .contains(QStringLiteral("api:Subgame")));
    EXPECT_FALSE(supported("BidLife | StartBidding$ 0 | BidSubAbility$ DBLose", ""));
    EXPECT_FALSE(supported("BidLife | StartBidding$ Lots | BidSubAbility$ DBLose", chain));
    EXPECT_FALSE(supported("BidLife | StartBidding$ 1 | OtherBidder$ Nobody | BidSubAbility$ DBLose", chain));
}

TEST(LifeManaSmall, ExchangeLifeVariantSwapsLifeWithPowerOrToughness)
{
    EXPECT_TRUE(supported("ExchangeLifeVariant | Defined$ You | Mode$ Power"));
    EXPECT_TRUE(supported("ExchangeLifeVariant | Defined$ You | Mode$ Toughness"));
    EXPECT_TRUE(supported("ExchangeLifeVariant | ValidTgts$ Opponent | Mode$ Toughness"));
    EXPECT_FALSE(supported("ExchangeLifeVariant | Defined$ You | Mode$ Color"));
    EXPECT_TRUE(reasons("ExchangeLifeVariant | Defined$ You | Mode$ Color")
                    .contains(QStringLiteral("param:ExchangeLifeVariant.Mode")));
    EXPECT_FALSE(supported("ExchangeLifeVariant | Defined$ You"));
}

TEST(LifeManaSmall, DrainManaEmptiesAPlayersPool)
{
    EXPECT_TRUE(supported("DrainMana | Defined$ Player"));
    EXPECT_TRUE(supported("DrainMana | Defined$ You | DrainMana$ True"));
    EXPECT_TRUE(supported("DrainMana | Defined$ Player | RememberDrainedMana$ True | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"));
    EXPECT_FALSE(supported("DrainMana | Defined$ Player | DrainMana$ Maybe"));
    EXPECT_FALSE(supported("DrainMana | Defined$ Nobody"));
}

TEST(LifeManaSmall, ExchangePowerSwapsTwoTargetsForADuration)
{
    EXPECT_TRUE(supported("ExchangePower | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TargetUnique$ True | "
                          "BasePower$ True | Duration$ Perpetual"));
    EXPECT_TRUE(
        supported("ExchangePower | ValidTgts$ Creature.blockedBySource | Defined$ Self | Duration$ UntilEndOfCombat"));
    EXPECT_FALSE(supported("ExchangePower | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 1"));
    EXPECT_FALSE(supported("ExchangePower | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | Duration$ Forever"));
}

TEST(LifeManaSmall, ChangeXReadsTheTriggeredSpellAbility)
{
    const char *trigger = "Mode$ SpellCast | ValidCard$ Card | Execute$ TrigChangeX";
    EXPECT_TRUE(triggerSupport(trigger, "SVar:TrigChangeX:DB$ ChangeX | Defined$ TriggeredSpellAbility | Value$ 5\n")
                    .supported);
    // Without a trigger there is no spell ability to change.
    EXPECT_FALSE(supported("ChangeX | Defined$ TriggeredSpellAbility | Value$ 5"));
    // The expression form is not read yet.
    EXPECT_FALSE(triggerSupport(trigger, "SVar:TrigChangeX:DB$ ChangeX | Defined$ TriggeredSpellAbility | "
                                         "Value$ TriggeredSpellAbility>Count$xPaid/Twice\n")
                     .supported);
}

TEST(LifeManaSmall, ChooseEvenOddIsTheCastersChoice)
{
    EXPECT_TRUE(supported("ChooseEvenOdd"));
    EXPECT_TRUE(supported("ChooseEvenOdd | Defined$ You"));
    EXPECT_FALSE(supported("ChooseEvenOdd | Defined$ Opponent"));
}
