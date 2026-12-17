/** @file deal_damage_defined_support_test.cpp
 *  @brief DAMAGE-DEFINED: the card-valued `Defined$` forms DealDamage reads besides Targeted and TriggeredTarget
 *         (Self, Enchanted, Equipped, Remembered, TriggeredCard, TriggeredAttacker; resolved by
 *         definedresolver::resolveCards in the server library). This covers the support-side gating in
 *         script_support.cpp; the resolve side is tests/movecard_tests/deal_damage_defined_test.cpp.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList reasonsForChain(const QString &abilities)
{
    CardScriptLibrary library;
    library.addScript("x", ("Name:Test Spell\nManaCost:R\nTypes:Instant\n" + abilities).toUtf8().constData());
    const auto lookup = library.find(QStringLiteral("Test Spell"));
    if (!lookup) {
        return {QStringLiteral("no script")};
    }
    const FaceSupport support = checkSupport(lookup.script->faces[lookup.face]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &a : support.abilities) {
        out += a.reasons;
    }
    return out;
}

} // namespace

TEST(DealDamageDefinedTest, CardFormsNeedingNoTriggerAreSupported)
{
    for (const char *form : {"Self", "Enchanted", "Equipped"}) {
        EXPECT_TRUE(
            reasons(QByteArray("DB$ DealDamage | Defined$ ").append(form).append(" | NumDmg$ 2").constData()).isEmpty())
            << form;
    }
}

TEST(DealDamageDefinedTest, TriggeredFormsNeedTheMatchingTriggerScope)
{
    EXPECT_TRUE(
        reasons("DB$ DealDamage | Defined$ TriggeredCard | NumDmg$ 2").contains("defined:DealDamage.TriggeredCard"));
    EXPECT_TRUE(reasons("DB$ DealDamage | Defined$ TriggeredAttacker | NumDmg$ 2")
                    .contains("defined:DealDamage.TriggeredAttacker"));
    TriggerScope entered;
    entered.hasTriggeredCard = true;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DealDamage | Defined$ TriggeredCard | NumDmg$ 2"), false,
                                 nullptr, entered)
                    .isEmpty());
    TriggerScope attacked;
    attacked.hasTriggeredAttacker = true;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DealDamage | Defined$ TriggeredAttacker | NumDmg$ 2"), false,
                                 nullptr, attacked)
                    .isEmpty());
}

TEST(DealDamageDefinedTest, ACardFormDoesNotCombineWithValidTgts)
{
    EXPECT_FALSE(reasons("DB$ DealDamage | Defined$ Self | ValidTgts$ Creature | NumDmg$ 2").isEmpty());
}

TEST(DealDamageDefinedTest, PlayerFormsStaySupported)
{
    for (const char *form : {"You", "Opponent", "Player.Opponent"}) {
        EXPECT_TRUE(
            reasons(QByteArray("DB$ DealDamage | Defined$ ").append(form).append(" | NumDmg$ 2").constData()).isEmpty())
            << form;
    }
    // A form neither a player name nor one of the six card forms stays manual, named.
    EXPECT_TRUE(reasons("DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 2")
                    .contains("defined:DealDamage.TriggeredActivator"));
}

TEST(DealDamageDefinedTest, RememberedNeedsAnEarlierProducerInTheSameChain)
{
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | Defined$ Remembered | NumDmg$ 2\n")
                    .contains("defined:DealDamage.Remembered-without-producer"));
    EXPECT_TRUE(reasonsForChain("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                                "RememberChanged$ True | SubAbility$ B\nSVar:B:DB$ DealDamage | Defined$ Remembered | "
                                "NumDmg$ 2\n")
                    .isEmpty());
}

TEST(DealDamageDefinedTest, RememberDamagedIsAProducerForDefinedRemembered)
{
    // DR2g: Defined$ Remembered after a RememberDamaged$ True link reads the damaged permanents.
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | RememberDamaged$ True | "
                                "SubAbility$ B\nSVar:B:DB$ Pump | Defined$ Remembered | NumAtt$ 1 | SubAbility$ C\n"
                                "SVar:C:DB$ Cleanup | ClearRemembered$ True\n")
                    .isEmpty());
    EXPECT_TRUE(reasonsForChain("A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 1 | RememberDamaged$ True | "
                                "SubAbility$ B\nSVar:B:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                    .isEmpty());
    // Without the flag the later read still has no producer.
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ B\n"
                                "SVar:B:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                    .contains("defined:Pump.Remembered-without-producer"));
    // RememberDamaged$ False is not a producer and a non-True value is refused.
    EXPECT_FALSE(reasons("DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | RememberDamaged$ Bogus").isEmpty());
}

TEST(DealDamageDefinedTest, RememberDamagedFeedsAConditionDefinedRemembered)
{
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | RememberDamaged$ True | "
                                "SubAbility$ B\nSVar:B:DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ Remembered | "
                                "ConditionPresent$ Card.nonRed | ConditionCompare$ GE1\n")
                    .isEmpty());
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ B\n"
                                "SVar:B:DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ Remembered | "
                                "ConditionPresent$ Card.nonRed | ConditionCompare$ GE1\n")
                    .contains("condition:Remembered-without-producer"));
}

TEST(DealDamageDefinedTest, RememberedSizeStaysManualWhenAPlayerMayHaveBeenDamaged)
{
    // The list holds permanents only, so a count after damage that may reach a player would be short.
    const QString tail = "SVar:B:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                         "SVar:X:Remembered$Amount\n";
    EXPECT_FALSE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | RememberDamaged$ True | "
                                 "SubAbility$ B\n" +
                                 tail)
                     .isEmpty());
    EXPECT_TRUE(reasonsForChain("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | RememberDamaged$ True | "
                                "SubAbility$ B\n" +
                                tail)
                    .isEmpty());
}
