/** @file t8_702_set_constraint_part_2_test.cpp
 *  @brief ChooseCard `DefinedCards$ TriggeredSources`: the damage sources of a batch trigger are the pool.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

rules::ChooseCardSpec specOf(const char *link)
{
    return rules::ChooseCardSpec::parse(rules::ScriptAbility::parse(QString::fromUtf8(link)), nullptr);
}

bool anyReasonContains(const rules::FaceSupport &support, const char *needle)
{
    for (const auto &ability : support.abilities) {
        for (const QString &reason : ability.reasons) {
            if (reason.contains(QLatin1String(needle))) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST(SetConstraintPart2, TriggeredSourcesIsAReadPool)
{
    const rules::ChooseCardSpec spec = specOf("DB$ ChooseCard | DefinedCards$ TriggeredSources | Mandatory$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("TriggeredSources"));
}

TEST(SetConstraintPart2, UnknownDefinedPoolStaysManual)
{
    const rules::ChooseCardSpec spec = specOf("DB$ ChooseCard | DefinedCards$ TriggeredSpellAbilityTargets");
    EXPECT_FALSE(spec.reasons.isEmpty());
}

TEST(SetConstraintPart2, ChooseOneOfTheDamageSourcesIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Tide\nTypes:Creature Merfolk\nPT:3/3\n"
        "T:Mode$ DamageDoneOnce | CombatDamage$ True | ValidSource$ Creature.YouCtrl+!token+Other | "
        "ValidTarget$ Player | TriggerZones$ Battlefield | Execute$ TrigChoose\n"
        "SVar:TrigChoose:DB$ ChooseCard | DefinedCards$ TriggeredSources | Mandatory$ True | SubAbility$ DBConjure\n"
        "SVar:DBConjure:DB$ MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(anyReasonContains(support, "definedcards.TriggeredSources"));
}
