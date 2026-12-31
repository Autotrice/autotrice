/** @file train_t8_390_effect_memory_remembered_and_imprinted_imprin_p1_test.cpp
 *  @brief `ImprintCards$` forms read from the effect's own context (`Enchanted`, `OriginalHost`,
 *         `OriginalHost.inZoneBattlefield`, `AttachedBy Sacrificed`) on an Effect link, and `ImprintCards$ Remembered`
 *         on an Animate link: the support check no longer raises the `param:...ImprintCards` reasons. Scripts are the
 *         Forge lines of Kithkin Armor, Ward of Piety, Torrent of Lava, Discord and Massimo.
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

// Kithkin Armor: the creature the sacrificed Aura was attached to is imprinted.
TEST(EffectImprintFormsP1, AttachedBySacrificedIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ Effect | Cost$ Sac<1/CARDNAME> | ReplacementEffects$ R | ImprintCards$ AttachedBy Sacrificed\n"
        "SVar:R:Event$ DamageDone | ValidSource$ Card.Red | ValidTarget$ Card.IsImprinted | "
        "ReplaceWith$ Exile | PreventionEffect$ True | Description$ x\n"
        "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n",
        QStringLiteral("Enchantment Aura"));
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

// Ward of Piety: `ImprintCards$ Enchanted`.
TEST(EffectImprintFormsP1, EnchantedIsRead)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ 1 W | ValidTgts$ Any | ReplacementEffects$ R | RememberObjects$ Targeted | "
                    "ImprintCards$ Enchanted | ExileOnMoved$ Battlefield\n"
                    "SVar:R:Event$ DamageDone | ValidTarget$ Card.IsImprinted | ReplaceWith$ Exile | Description$ x\n"
                    "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n",
                    QStringLiteral("Enchantment Aura"));
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards.Enchanted"))) << reasons.join(", ").toStdString();
}

// Torrent of Lava (granted to creatures) and Discord: `OriginalHost`, with and without the zone filter.
TEST(EffectImprintFormsP1, OriginalHostIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ Effect | Cost$ T | RememberObjects$ Self | ImprintCards$ OriginalHost | ReplacementEffects$ R | "
        "ForgetOnMoved$ Battlefield\n"
        "SVar:R:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card.IsImprinted | "
        "ValidTarget$ Card.IsRemembered | ReplaceWith$ Exile | PreventionEffect$ True | Description$ x\n"
        "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

TEST(EffectImprintFormsP1, OriginalHostInZoneBattlefieldIsRead)
{
    const QStringList reasons =
        faceReasons("T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ E | "
                    "TriggerDescription$ x\n"
                    "SVar:E:DB$ Effect | Triggers$ T2 | Duration$ UntilYourNextEndStep | "
                    "ImprintCards$ OriginalHost.inZoneBattlefield\n"
                    "SVar:T2:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | Static$ True | "
                    "ValidCard$ Card.IsImprinted | TriggerZones$ Command | Execute$ C\n"
                    "SVar:C:DB$ Cleanup | ClearImprinted$ True\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("ImprintCards"))) << reasons.join(", ").toStdString();
}

TEST(EffectImprintFormsP1, OriginalHostFormParsesItsFilter)
{
    const rules::DefinedSpec spec = rules::DefinedSpec::parse(QStringLiteral("OriginalHost.inZoneBattlefield"));
    EXPECT_EQ(spec.kind, rules::DefinedSpec::OriginalHost);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_FALSE(spec.selector.source.isEmpty());
}

// A form the shared reader doesn't know still stays manual.
TEST(EffectImprintFormsP1, UnknownFormStaysManual)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ImprintCards$ NoSuchForm | ReplacementEffects$ R\n"
                    "SVar:R:Event$ DamageDone | ValidTarget$ Card.IsImprinted | ReplaceWith$ X | Description$ x\n"
                    "SVar:X:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n");
    EXPECT_TRUE(raises(reasons, QStringLiteral("ImprintCards.NoSuchForm"))) << reasons.join(", ").toStdString();
}

// Massimo: the animated creature imprints the cards the chain remembered.
TEST(AnimateImprintRememberedP1, ImprintCardsRememberedIsRead)
{
    const QStringList reasons = faceReasons(
        "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ Exile | "
        "TriggerZones$ Battlefield\n"
        "SVar:Exile:DB$ ChangeZone | ValidTgts$ Instant.cmcEQ1+YouOwn | TargetMin$ 0 | TargetMax$ 1 | "
        "Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | SubAbility$ Anim\n"
        "SVar:Anim:DB$ Animate | Defined$ TriggeredCardLKICopy | Triggers$ Dmg | ConditionDefined$ Remembered | "
        "ConditionPresent$ Card | Duration$ Permanent | ImprintCards$ Remembered | SubAbility$ Clean\n"
        "SVar:Dmg:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
        "TriggerZones$ Battlefield | Execute$ Play | TriggerDescription$ x\n"
        "SVar:Play:DB$ Play | Defined$ Imprinted | ValidZone$ Exile | CopyCard$ True | ValidSA$ Spell | "
        "WithoutManaCost$ True | Optional$ True\n"
        "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("Animate.ImprintCards"))) << reasons.join(", ").toStdString();
}

// Only `Remembered` is read on an Animate; another value stays manual.
TEST(AnimateImprintRememberedP1, OtherValueStaysManual)
{
    const QStringList reasons =
        faceReasons("A:AB$ Animate | Cost$ T | Defined$ Self | Duration$ Permanent | ImprintCards$ Targeted\n");
    EXPECT_TRUE(raises(reasons, QStringLiteral("Animate.ImprintCards"))) << reasons.join(", ").toStdString();
}
