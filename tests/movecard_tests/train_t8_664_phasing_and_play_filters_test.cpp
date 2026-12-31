/** @file train_t8_664_phasing_and_play_filters_test.cpp
 *  @brief t8-664: a Play whose `ValidSA$` names a land alternative (`SpellAbility.Land`) next to a spell with a
 *         trigger-supplied mana value bound. The scripts reuse the Forge text of made-up cards.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kPeek =
    "Name:Test Envoy\nManaCost:1 B R G\nTypes:Creature Lizard\nPT:5/4\n"
    "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigPeek | "
    "TriggerZones$ Battlefield | TriggerDescription$ x\n"
    "SVar:TrigPeek:DB$ PeekAndReveal | PeekAmount$ 1 | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBPlay\n"
    "SVar:DBPlay:DB$ Play | Optional$ True | Defined$ Remembered | ValidSA$ %1 | WithoutManaCost$ True | "
    "ForgetPlayed$ True | SubAbility$ DBChangeZone\n"
    "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | SubAbility$ "
    "DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:TriggerCount$DamageAmount\n";
} // namespace

TEST(T8664PlayFilters, LandOrBoundedSpellFromTheTopOfTheLibraryIsSupported)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kPeek).arg(QStringLiteral("SpellAbility.Land,Spell.cmcLEX")));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8664PlayFilters, AnUnknownSpellAbilityPropertyStillStaysManual)
{
    const QStringList r =
        reasonsOf(QString::fromLatin1(kPeek).arg(QStringLiteral("SpellAbility.Flurble,Spell.cmcLEX")));
    EXPECT_TRUE(r.contains(QStringLiteral("param:Play.ValidSA"))) << r.join(", ").toStdString();
}

TEST(T8664PlayFilters, PressTheEnemyShape)
{
    const QStringList r = reasonsOf(QStringLiteral(
        "Name:Test Press\nManaCost:2 U U\nTypes:Instant\n"
        "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ Stack,Battlefield "
        "| "
        "Origin$ Battlefield,Stack | Destination$ Hand | SubAbility$ DBMayPlay | SpellDescription$ x\n"
        "SVar:DBMayPlay:DB$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Instant.cmcLEZ,Sorcery.cmcLEZ | "
        "WithoutManaCost$ True | Optional$ True\n"
        "SVar:X:SpellTargeted$CardManaCostLKI\nSVar:Y:Targeted$CardManaCostLKI\nSVar:Z:SVar$X/Plus.Y\n"));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8664PlayFilters, TheLandAlternativeReadsAsALandCardSelectorAndNothingElseDoes)
{
    EXPECT_EQ(playSASelector(QStringLiteral("SpellAbility.Land")), QStringLiteral("Card.Land"));
    EXPECT_TRUE(playSASelector(QStringLiteral("SpellAbility")).isEmpty());
    EXPECT_TRUE(playSASelector(QStringLiteral("SpellAbility.Flurble")).isEmpty());
}
