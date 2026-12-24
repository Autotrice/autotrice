/** @file t8_075_card_valued_references_damagesource_test.cpp
 *  @brief t8-075: DamageSource$ reads its card through the shared DefinedSpec forms (Remembered, ChosenCard,
 *         Imprinted, TriggeredSource), each judged against the producer or trigger it needs. Made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList reasonsOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces.first()).abilities) {
        all << ability.reasons;
    }
    return all;
}

bool refusesDamageSource(const QString &lines)
{
    for (const QString &reason : reasonsOf(lines)) {
        if (reason.contains(QLatin1String("DamageSource")) || reason.contains(QLatin1String("without-producer"))) {
            return true;
        }
    }
    return false;
}

// Crush Underfoot shape: a ChooseCard link, then the chosen card deals the damage.
TEST(DamageSourceCardRefs, ChosenCardAfterChooseCardIsRead)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "A:SP$ ChooseCard | Defined$ You | Mandatory$ True | Choices$ Creature.YouCtrl | SubAbility$ DBDmg\n"
        "SVar:DBDmg:DB$ DealDamage | NumDmg$ 2 | DamageSource$ ChosenCard | ValidTgts$ Creature\n")));
}

TEST(DamageSourceCardRefs, ChosenCardWithoutChooseCardStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DealDamage | NumDmg$ 2 | DamageSource$ ChosenCard | ValidTgts$ Creature\n")));
}

// Arcbond shape: the effect remembers the target and its trigger's chain reads it as the damage source.
TEST(DamageSourceCardRefs, RememberedWithoutProducerStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Remembered\n")));
}

// Greatbow Doyen / Kediss shape: the trigger's DamageDone event supplies the source.
TEST(DamageSourceCardRefs, TriggeredSourceIsReadInADamageDoneTrigger)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Creature | TriggerZones$ Battlefield | "
        "Execute$ TrigDmg\n"
        "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredTargetController | DamageSource$ TriggeredSource | "
        "NumDmg$ 1\n")));
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
        "TriggerZones$ Battlefield | Execute$ TrigAll\n"
        "SVar:TrigAll:DB$ DamageAll | ValidPlayers$ Opponent | NumDmg$ 1 | DamageSource$ TriggeredSource\n")));
}

TEST(DamageSourceCardRefs, TriggeredSourceOutsideADamageTriggerStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDmg\n"
        "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Creature | DamageSource$ TriggeredSource | NumDmg$ 1\n")));
}

TEST(DamageSourceCardRefs, UnreadFormsStayManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | ValidTgts$ Creature\n")));
}

} // namespace
