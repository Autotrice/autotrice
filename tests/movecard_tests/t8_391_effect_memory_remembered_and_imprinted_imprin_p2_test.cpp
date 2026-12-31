/** @file t8_391_effect_memory_remembered_and_imprinted_imprin_p2_test.cpp
 *  @brief `ImprintCards$` forms `Remembered`, `ParentTarget`, `Valid <selector>`, `TriggeredAttacker` and
 *         `TargetedSource` (TargetOnly), and an Effect that both remembers and imprints `Imprinted`: the support
 *         check no longer raises the `param:...ImprintCards` reasons. Scripts are the Forge lines of Kor Chant,
 *         Grell Philosopher, Impulsive Maneuvers, Sudden Substitution and Flickerform.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList faceReasons(const QString &lines, const QString &types = QStringLiteral("Creature Test"))
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:") +
                                                              types + QStringLiteral("\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raises(const QStringList &reasons, const QString &needle)
{
    for (const QString &reason : reasons) {
        if (reason.contains(needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

// Grell Philosopher: `ImprintCards$ Valid <selector>` beside a targeted remember.
TEST(EffectImprintFormsP2, ValidSelectorIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ Effect | Cost$ T | ValidTgts$ Card.Artifact+OppCtrl | TgtZone$ Battlefield | StaticAbilities$ S | "
        "RememberLKI$ Targeted | ImprintCards$ Valid Creature.Horror+YouCtrl | ForgetOnMoved$ Battlefield\n"
        "SVar:S:Mode$ Continuous | Affected$ Card.IsImprinted | GainsAbilitiesOfDefined$ RememberedLKI\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

// Kor Chant: `ImprintCards$ ParentTarget` on a link with its own target.
TEST(EffectImprintFormsP2, ParentTargetIsRead)
{
    const QStringList reasons = faceReasons(
        "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature | TargetUnique$ True | ReplacementEffects$ R | "
        "ImprintCards$ ParentTarget | RememberObjects$ ThisTargetedCard\n"
        "SVar:R:Event$ DamageDone | ValidTarget$ Creature.IsImprinted | ReplaceWith$ X | DamageTarget$ Remembered | "
        "Description$ x\n"
        "SVar:X:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card\n",
        QStringLiteral("Instant"));
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

// Impulsive Maneuvers: `ImprintCards$ TriggeredAttacker`.
TEST(EffectImprintFormsP2, TriggeredAttackerIsRead)
{
    const QStringList reasons = faceReasons(
        "T:Mode$ Attacks | ValidCard$ Creature | Execute$ Win | TriggerZones$ Battlefield | TriggerDescription$ x\n"
        "SVar:Win:DB$ Effect | Name$ E | ReplacementEffects$ R | ImprintCards$ TriggeredAttacker\n"
        "SVar:R:Event$ DamageDone | ValidSource$ Card.IsImprinted | IsCombat$ True | ReplaceWith$ Exile | "
        "PreventionEffect$ True | Description$ x\n"
        "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n",
        QStringLiteral("Enchantment"));
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

// Flickerform-style: one set remembered, the imprint read from an earlier link kept.
TEST(EffectImprintFormsP2, RememberAndImprintedTogetherAreRead)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | Triggers$ T1 | RememberObjects$ Remembered | ImprintCards$ Imprinted | "
                    "Duration$ Permanent\n"
                    "SVar:T1:Mode$ Phase | Phase$ End of Turn | Execute$ Go | TriggerDescription$ x\n"
                    "SVar:Go:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards.remembers"))) << reasons.join(", ").toStdString();
}

// Sudden Substitution: `ImprintCards$ TargetedSource` on a TargetOnly whose targets are cards.
TEST(EffectImprintFormsP2, TargetOnlyTargetedSourceIsRead)
{
    const QStringList reasons =
        faceReasons("A:SP$ TargetOnly | TargetType$ Spell | ValidTgts$ Card.nonCreature | TgtZone$ Stack | "
                    "ImprintCards$ TargetedSource\n",
                    QStringLiteral("Instant"));
    EXPECT_FALSE(raises(reasons, QStringLiteral("TargetOnly.ImprintCards"))) << reasons.join(", ").toStdString();
}

// A TargetOnly that targets a player still keeps no imprint.
TEST(EffectImprintFormsP2, TargetOnlyPlayerTargetStillRefused)
{
    const QStringList reasons =
        faceReasons("A:SP$ TargetOnly | ValidTgts$ Player | ImprintCards$ TargetedSource\n", QStringLiteral("Instant"));
    EXPECT_TRUE(raises(reasons, QStringLiteral("TargetOnly.ImprintCards"))) << reasons.join(", ").toStdString();
}

// An unknown imprint form is still refused.
TEST(EffectImprintFormsP2, UnknownFormStillRefused)
{
    const QStringList reasons = faceReasons("A:AB$ Effect | Cost$ T | ImprintCards$ Bogus\n");
    EXPECT_TRUE(raises(reasons, QStringLiteral("ImprintCards.Bogus"))) << reasons.join(", ").toStdString();
}
