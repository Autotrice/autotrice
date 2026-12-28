/** @file t8_346_card_valued_references_smaller_keys_part_3_p5_test.cpp
 *  @brief Defined$ Valid <selector> on SetState / Animate, and the other smaller card-valued reference words.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:3\nTypes:Creature\nPT:2/2\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

} // namespace

TEST(T8346P5, SetStateValidIncubatorToken)
{
    const QStringList r =
        reasonsOf("A:AB$ SetState | Cost$ T | Defined$ Valid Incubator.token+YouCtrl | Mode$ Transform\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8346P5, AnimateValidCreatureOther)
{
    const QStringList r =
        reasonsOf("A:AB$ Animate | Cost$ T | Power$ 3 | Toughness$ 3 | Defined$ Valid Creature.YouCtrl+Other\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8346P5, AnimateValidGraveyardStaysManual)
{
    const QStringList r =
        reasonsOf("A:AB$ Animate | Cost$ T | Power$ 3 | Toughness$ 3 | Defined$ ValidGraveyard Creature.YouOwn\n");
    EXPECT_FALSE(r.isEmpty());
}

TEST(T8346P5, AnimateValidWithUnreadSelectorStaysManual)
{
    const QStringList r =
        reasonsOf("A:AB$ Animate | Cost$ T | Power$ 3 | Toughness$ 3 | Defined$ Valid Creature.NoSuchProperty\n");
    EXPECT_FALSE(r.isEmpty());
}

TEST(T8346P5, GlissaHeraldOfPredation)
{
    const QStringList r = reasonsOf(
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ TrigCharm | TriggerZones$ Battlefield\n"
        "SVar:TrigCharm:DB$ Charm | Choices$ Incubate,Transform\n"
        "SVar:Incubate:DB$ Incubate | Amount$ 2 | Times$ 2\n"
        "SVar:Transform:DB$ SetState | Defined$ Valid Incubator.token+YouCtrl | Mode$ Transform\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8346P5, SitaVarmaMaskedRacer)
{
    const QStringList r = reasonsOf("A:AB$ PutCounter | Cost$ X G G U | Defined$ Self | CounterType$ P1P1 | "
                                    "CounterNum$ X | SubAbility$ DBAnimateAll\n"
                                    "SVar:DBAnimateAll:DB$ Animate | Power$ Y | Toughness$ Y | Defined$ Valid "
                                    "Creature.YouCtrl+Other | Optional$ True\n"
                                    "SVar:X:Count$xPaid\nSVar:Y:Count$CardPower\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}
