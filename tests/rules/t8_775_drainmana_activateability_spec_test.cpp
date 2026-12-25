// t8-775: ActivateAbility (a land's mana abilities, Type$ Land | ManaAbility$ True) and DrainMana$ True. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport support(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}
} // namespace

TEST(T8775DrainManaActivateAbilitySpec, DrainPowerShapeIsSupported)
{
    EXPECT_TRUE(support("ActivateAbility | ValidTgts$ Player | Type$ Land | ManaAbility$ True | SubAbility$ DB",
                        "SVar:DB:DB$ DrainMana | Defined$ Targeted | DrainMana$ True")
                    .supported);
}

TEST(T8775DrainManaActivateAbilitySpec, OtherActivationsStayManual)
{
    const AbilitySupport creature = support("ActivateAbility | ValidTgts$ Player | Type$ Creature | ManaAbility$ True");
    EXPECT_FALSE(creature.supported);
    EXPECT_TRUE(creature.reasons.contains(QStringLiteral("param:ActivateAbility.Type")));
    const AbilitySupport any = support("ActivateAbility | ValidTgts$ Player | Type$ Land | ManaAbility$ False");
    EXPECT_FALSE(any.supported);
    EXPECT_TRUE(any.reasons.contains(QStringLiteral("param:ActivateAbility.ManaAbility")));
    EXPECT_FALSE(
        support("ActivateAbility | ValidTgts$ Player | Type$ Land | ManaAbility$ True | Optional$ Foo").supported);
}

TEST(T8775DrainManaActivateAbilitySpec, RememberedDrainedManaStaysManual)
{
    const AbilitySupport remember = support("DrainMana | Defined$ You | RememberDrainedMana$ True");
    EXPECT_FALSE(remember.supported);
    EXPECT_TRUE(remember.reasons.contains(QStringLiteral("param:DrainMana.RememberDrainedMana")));
}

TEST(T8775DrainManaActivateAbilitySpec, ActivationMissingItsTypeOrManaAbilityStaysManual)
{
    const AbilitySupport noType = support("ActivateAbility | ValidTgts$ Player | ManaAbility$ True");
    EXPECT_FALSE(noType.supported);
    EXPECT_TRUE(noType.reasons.contains(QStringLiteral("param:ActivateAbility.Type")));
    const AbilitySupport noMana = support("ActivateAbility | ValidTgts$ Player | Type$ Land");
    EXPECT_FALSE(noMana.supported);
    EXPECT_TRUE(noMana.reasons.contains(QStringLiteral("param:ActivateAbility.ManaAbility")));
}
