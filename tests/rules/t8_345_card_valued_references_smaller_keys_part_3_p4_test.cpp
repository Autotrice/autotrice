/** @file t8_345_card_valued_references_smaller_keys_part_3_p4_test.cpp
 *  @brief `ConditionDefined$ TopOfLibrary` (Galvanoth) reads the top card of the caster's library through
 *         DefinedSpec, so a Play of the top card gated on its type is supported.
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
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:3\nTypes:Creature Beast\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

} // namespace

TEST(TopOfLibraryCondition, GalvanothIsSupported)
{
    const QStringList reasons = reasonsOf(
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | "
        "OptionalDecider$ You\n"
        "SVar:TrigPeek:DB$ PeekAndReveal | NoReveal$ True | SubAbility$ TrigPlay\n"
        "SVar:TrigPlay:DB$ Play | Defined$ TopOfLibrary | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | "
        "ConditionDefined$ TopOfLibrary | ConditionPresent$ Instant,Sorcery\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(TopOfLibraryCondition, OtherUnreadFormsStayRefused)
{
    const QStringList reasons = reasonsOf(
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPlay\n"
        "SVar:TrigPlay:DB$ Play | Defined$ TopOfLibrary | ConditionDefined$ NoSuchWord | ConditionPresent$ Instant\n");
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(TappedCondition, CinematicPhoenixIsSupported)
{
    const QStringList reasons = reasonsOf(
        "A:AB$ ChangeZone | Cost$ tapXType<6/Creature> | Origin$ Graveyard | Destination$ Battlefield | "
        "ActivationZone$ Graveyard | SubAbility$ CheckWin\n"
        "SVar:CheckWin:DB$ WinsGame | Defined$ You | ConditionDefined$ Tapped | ConditionPresent$ Creature.Legendary | "
        "ConditionCompare$ EQ6\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(TappedCondition, StaysRefusedWhenTheCostTapsNothingRecorded)
{
    const QStringList reasons = reasonsOf(
        "A:AB$ ChangeZone | Cost$ 1 T | Origin$ Graveyard | Destination$ Battlefield | ActivationZone$ Graveyard | "
        "SubAbility$ CheckWin\n"
        "SVar:CheckWin:DB$ WinsGame | Defined$ You | ConditionDefined$ Tapped | ConditionPresent$ Creature.Legendary | "
        "ConditionCompare$ EQ6\n");
    EXPECT_FALSE(reasons.isEmpty());
}
