// Static CastWithFlash: `EffectZone$ Command` on a flash grant hosted by a DB$ Effect (Alchemist's Refuge shape).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList staticReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}

bool effectSupported(const char *line)
{
    const ScriptAbility link = ScriptAbility::parse("AB$ Effect | Cost$ T | StaticAbilities$ Flash | Duration$ EOT");
    return EffectStaticSpec::parse(link, {{"Flash", QString::fromLatin1(line)}}).supported();
}
} // namespace

TEST(SwflashSpecTest, CommandZoneIsReadOnTheFlashGrant)
{
    const CastRestrictionStatic s = CastRestrictionStatic::parse(ScriptAbility::parse(
        "Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | EffectZone$ Command"));
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.commandZone);
    EXPECT_FALSE(s.everyZone);
}

TEST(SwflashSpecTest, EffectHostedCommandZoneFlashIsSupported)
{
    EXPECT_TRUE(
        effectSupported("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | EffectZone$ Command"));
    EXPECT_TRUE(effectSupported("Mode$ CastWithFlash | ValidCard$ Creature | Caster$ You | EffectZone$ Command"));
    // Still manual.
    EXPECT_FALSE(
        effectSupported("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | EffectZone$ Exile"));
    EXPECT_FALSE(
        effectSupported("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | EffectZone$ All"));
    EXPECT_FALSE(effectSupported(
        "Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Activated | Caster$ You | EffectZone$ Command"));
}

TEST(SwflashSpecTest, CommandZoneOnACardsOwnStaticIsRead)
{
    // The server reads it while the card is in the command zone (a vanguard or scheme card, #3157).
    EXPECT_TRUE(
        staticReasons("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | EffectZone$ Command")
            .isEmpty());
    EXPECT_TRUE(staticReasons("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You").isEmpty());
    EXPECT_TRUE(staticReasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | EffectZone$ Command").isEmpty());
}
