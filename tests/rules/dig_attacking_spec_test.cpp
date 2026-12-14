// W22-13 Dig/DigUntil Attacking$: Put creatures onto battlefield attacking via combat::enterAttacking
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const QString &ability)
{
    return checkAbilityLink(ScriptAbility::parse(ability));
}
} // namespace

TEST(DigAttackingSpecTest, DigAttackingSupportedOnlyOnBattlefield)
{
    EXPECT_EQ(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Attacking$ True"),
              QStringList{});
    EXPECT_EQ(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Tapped$ True | "
                    "Attacking$ True"),
              QStringList{});

    const QString kReason = QStringLiteral("param:Dig.Attacking");
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | Attacking$ True").contains(kReason));
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Hand | Attacking$ True")
                    .contains(kReason));
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Exile | Attacking$ True")
                    .contains(kReason));
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Attacking$ False")
                    .contains(kReason));
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Attacking$ "
                      "TriggeredDefender")
                    .contains(kReason));
}

TEST(DigAttackingSpecTest, DigMultipleAttackingSupportedOnlyOnBattlefield)
{
    EXPECT_EQ(
        check("SP$ DigMultiple | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Attacking$ True"),
        QStringList{});

    const QString kReason = QStringLiteral("param:DigMultiple.Attacking");
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Hand | Attacking$ True")
                    .contains(kReason));
    EXPECT_TRUE(
        check("SP$ DigMultiple | DigNum$ 3 | ChangeValid$ Creature | DestinationZone$ Battlefield | Attacking$ False")
            .contains(kReason));
}

TEST(DigAttackingSpecTest, DigUntilAttackingSupportedOnlyOnBattlefield)
{
    EXPECT_EQ(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Attacking$ True"), QStringList{});
    EXPECT_EQ(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Tapped$ True | Attacking$ True | "
                    "RevealRandomOrder$ True"),
              QStringList{});
    EXPECT_EQ(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | GainControl$ True | "
                    "Attacking$ True"),
              QStringList{});

    const QString kReason = QStringLiteral("param:DigUntil.Attacking");
    EXPECT_TRUE(check("SP$ DigUntil | Valid$ Creature | Attacking$ True").contains(kReason));
    EXPECT_TRUE(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Hand | Attacking$ True").contains(kReason));
    EXPECT_TRUE(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Exile | Attacking$ True").contains(kReason));
    EXPECT_TRUE(
        check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Attacking$ False").contains(kReason));
    EXPECT_TRUE(check("SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Attacking$ TriggeredDefender")
                    .contains(kReason));
}

TEST(DigAttackingSpecTest, FullCardsWithDigAndDigUntilAttackingAreSupported)
{
    const QString digCard =
        QStringLiteral("Name:Test Rally Dig\nManaCost:2 R\nTypes:Instant\n"
                       "A:SP$ Dig | DigNum$ 2 | ChangeValid$ Creature | DestinationZone$ Battlefield | "
                       "Tapped$ True | Attacking$ True\n");
    const FaceSupport digSupport = checkSupport(CardScript::parse(digCard).faces[0]);
    EXPECT_FALSE(digSupport.vetoed);
    ASSERT_EQ(digSupport.abilities.size(), 1);
    EXPECT_TRUE(digSupport.abilities[0].supported) << digSupport.abilities[0].reasons.join(", ").toStdString();

    const QString digUntilCard =
        QStringLiteral("Name:Test Squad DigUntil\nManaCost:3 R\nTypes:Creature\nPT:2/2\n"
                       "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDig | TriggerZones$ Battlefield\n"
                       "SVar:TrigDig:DB$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Tapped$ True | "
                       "Attacking$ True | RevealRandomOrder$ True\n");
    const FaceSupport untilSupport = checkSupport(CardScript::parse(digUntilCard).faces[0]);
    EXPECT_FALSE(untilSupport.vetoed);
    ASSERT_EQ(untilSupport.abilities.size(), 1);
    EXPECT_TRUE(untilSupport.abilities[0].supported) << untilSupport.abilities[0].reasons.join(", ").toStdString();
}
