// t6-remember-other-producers-b: the remaining Remember*/Forget*/Imprint* keys on other APIs. A producer's memory is
// read by the next link of the same resolve (Defined$ Remembered, Remembered$Amount, Remembered$CardPower).
// Scripts are made-up cards.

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

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}

/// The next link that puts a counter on the cards that were remembered.
const char *kCounterRemembered = "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1";
} // namespace

TEST(T6RememberOtherProducersB, PhasesRemembersAffectedPermanents)
{
    EXPECT_TRUE(
        supported("Phases | ValidTgts$ Creature | RememberAffected$ True | SubAbility$ DBPut", kCounterRemembered));
    // The flag is what makes the later link readable: without it the PutCounter has no producer.
    EXPECT_FALSE(supported("Phases | ValidTgts$ Creature | SubAbility$ DBPut", kCounterRemembered));
    // Only a flag is read.
    EXPECT_FALSE(supported("Phases | ValidTgts$ Creature | RememberAffected$ Maybe"));
    EXPECT_TRUE(reasons("Phases | ValidTgts$ Creature | RememberAffected$ Maybe")
                    .contains(QStringLiteral("param:Phases.RememberAffected")));
}

TEST(T6RememberOtherProducersB, PhasesRemembersValidCards)
{
    EXPECT_TRUE(supported("Phases | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                          "RememberValids$ True | SubAbility$ DBPut",
                          kCounterRemembered));
    EXPECT_FALSE(supported("Phases | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | SubAbility$ DBPut",
                           kCounterRemembered));
    EXPECT_FALSE(supported("Phases | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                           "RememberValids$ Maybe"));
    EXPECT_TRUE(reasons("Phases | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                        "RememberValids$ Maybe")
                    .contains(QStringLiteral("param:Phases.RememberValids")));
}

TEST(T6RememberOtherProducersB, AlterAttributeRemembersAlteredCards)
{
    EXPECT_TRUE(supported("AlterAttribute | Defined$ Self | Attributes$ Suspected | RememberAltered$ True | "
                          "SubAbility$ DBPut",
                          kCounterRemembered));
    EXPECT_FALSE(
        supported("AlterAttribute | Defined$ Self | Attributes$ Suspected | SubAbility$ DBPut", kCounterRemembered));
    EXPECT_FALSE(supported("AlterAttribute | Defined$ Self | Attributes$ Suspected | RememberAltered$ Maybe"));
    EXPECT_TRUE(reasons("AlterAttribute | Defined$ Self | Attributes$ Suspected | RememberAltered$ Maybe")
                    .contains(QStringLiteral("param:AlterAttribute.RememberAltered")));
}

TEST(T6RememberOtherProducersB, ChooseSourceRemembersTheChosenCard)
{
    EXPECT_TRUE(supported("ChooseSource | Defined$ You | Choices$ Card | RememberChosen$ True | SubAbility$ DBPut",
                          kCounterRemembered));
    EXPECT_FALSE(supported("ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBPut", kCounterRemembered));
    EXPECT_FALSE(supported("ChooseSource | Defined$ You | Choices$ Card | RememberChosen$ Maybe"));
    EXPECT_TRUE(reasons("ChooseSource | Defined$ You | Choices$ Card | RememberChosen$ Maybe")
                    .contains(QStringLiteral("param:ChooseSource.RememberChosen")));
}

TEST(T6RememberOtherProducersB, ChooseNumberRemembersTheChosenNumber)
{
    const char *reader = "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber";
    EXPECT_TRUE(supported("ChooseNumber | Min$ 1 | Max$ 3 | RememberChosen$ True | SubAbility$ DBDraw", reader));
    EXPECT_TRUE(supported("ChooseNumber | Min$ 1 | Max$ 3 | RememberHighest$ True | SubAbility$ DBDraw", reader));
    // Without a remembering flag the later link reads no chosen number: the choice is unused.
    EXPECT_FALSE(supported("ChooseNumber | Min$ 1 | Max$ 3 | SubAbility$ DBDraw", reader));
    EXPECT_FALSE(supported("ChooseNumber | Min$ 1 | Max$ 3 | RememberChosen$ Maybe"));
    EXPECT_TRUE(reasons("ChooseNumber | Min$ 1 | Max$ 3 | RememberChosen$ Maybe")
                    .contains(QStringLiteral("param:ChooseNumber.RememberChosen")));
    EXPECT_TRUE(reasons("ChooseNumber | Min$ 1 | Max$ 3 | RememberHighest$ Maybe")
                    .contains(QStringLiteral("param:ChooseNumber.RememberHighest")));
}
