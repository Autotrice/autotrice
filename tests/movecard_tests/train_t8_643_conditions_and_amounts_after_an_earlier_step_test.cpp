/** @file train_t8_643_conditions_and_amounts_after_an_earlier_step_test.cpp
 *  @brief t8-643: a gate on the chain's target after a Destroy of that target reads the target as it was (CR 608.2h).
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList reasonsOfCard(const QString &text)
{
    QStringList out;
    for (const rules::CardFace &face : rules::CardScript::parse(text).faces) {
        for (const auto &a : rules::checkSupport(face).abilities) {
            out += a.reasons;
        }
    }
    return out;
}

const char *kProphesiedEnd = "Name:Prophesied End\nManaCost:1 W\nTypes:Instant\n"
                             "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                             "SVar:DBDraw:DB$ Draw | Defined$ TargetedController | ConditionDefined$ Targeted | "
                             "ConditionPresent$ Card.!attacking\n";
const char *kFallers = "Name:Faller's Faithful\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:3/1\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ TrigDestroy\n"
                       "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
                       "SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ TargetedController | "
                       "ConditionDefined$ Targeted | ConditionPresent$ Card.!wasDealtDamageThisTurn\n";
const char *kAzog = "Name:Azog, Moria's Ruin\nManaCost:2 B\nTypes:Legendary Creature Goblin Soldier\nPT:1/3\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigDestroy\n"
                    "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
                    "SubAbility$ DBAmass\n"
                    "SVar:DBAmass:DB$ Amass | Type$ Goblin | Num$ X | Defined$ TargetedController | "
                    "SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.YouCtrl | "
                    "NumCards$ 1\nSVar:X:Targeted$CardPower\n";
} // namespace

TEST(T8_643, DestroyedTargetGateReadsTheTargetAsItWas)
{
    EXPECT_EQ(reasonsOfCard(QString::fromLatin1(kProphesiedEnd)), QStringList()) << "Prophesied End";
    EXPECT_EQ(reasonsOfCard(QString::fromLatin1(kFallers)), QStringList()) << "Faller's Faithful";
    EXPECT_EQ(reasonsOfCard(QString::fromLatin1(kAzog)), QStringList()) << "Azog";
}

TEST(T8_643, AnotherWriterBetweenStillRefuses)
{
    // A pump after the destroy changes nothing the gate reads, but a second targeting link makes "the target" unclear.
    const QString text =
        QStringLiteral("Name:T\nManaCost:W\nTypes:Instant\n"
                       "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDmg\n"
                       "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | "
                       "ConditionPresent$ Card.!attacking\n");
    EXPECT_TRUE(reasonsOfCard(text).join(',').contains(QStringLiteral("condition:after-")));
}

TEST(T8_643, DestroyedTargetGateAfterAPauseStillRefuses)
{
    // The resume segment runs after the Destroy moved the card, so the gate would read it in the graveyard.
    const QString text =
        QStringLiteral("Name:T\nManaCost:W\nTypes:Instant\n"
                       "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBScry\n"
                       "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.!attacking\n");
    EXPECT_TRUE(reasonsOfCard(text).join(',').contains(QStringLiteral("condition:after-")));
}

TEST(T8_643, TargetOnlyBeforeTheDestroyIsNotACountedTargetLink)
{
    // A neutral TargetOnly writes nothing; the resolver counts it as support does, so the gate stands.
    const QString text =
        QStringLiteral("Name:T\nManaCost:W\nTypes:Instant\n"
                       "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBDestroy\n"
                       "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.!attacking\n");
    EXPECT_EQ(reasonsOfCard(text), QStringList());
}
