/** @file t5_static_cast_restrict_test.cpp
 *  @brief t5b-static-cast-restrict: the Caster$ / Activator$ suffixes that name a player relative to the static's
 *         source (`Player.EnchantedBy`, `Player.EnchantedController`, `Player.attackedBySourceThisCombat`).
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList reasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T5StaticCastRestrict, CasterSuffixFormsAreRead)
{
    using C = CastRestrictionStatic::CasterSuffix;
    const struct
    {
        const char *line;
        C suffix;
    } cases[] = {
        {"Mode$ CantBeCast | ValidCard$ Creature | Caster$ Player.EnchantedController", C::EnchantedController},
        {"Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedBy", C::EnchantedBy},
        {"Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.attackedBySourceThisCombat",
         C::AttackedBySourceThisCombat},
    };
    for (const auto &c : cases) {
        const CastRestrictionStatic s = parse(c.line);
        EXPECT_TRUE(s.isSupported()) << c.line;
        EXPECT_EQ(s.casterSuffix, c.suffix) << c.line;
        EXPECT_EQ(s.who, ValidSelector::PlayerWord::Player) << c.line;
        // The base word covers every caster; the server narrows it by the source-relative suffix.
        EXPECT_TRUE(s.affectsCaster(true, true)) << c.line;
        EXPECT_TRUE(s.affectsCaster(false, false)) << c.line;
        EXPECT_TRUE(reasons(c.line).isEmpty()) << c.line;
    }
}

TEST(T5StaticCastRestrict, CasterSuffixNeedsThePlainPlayerWordAlone)
{
    // Activations read only `EnchantedBy` (#3031), the base word must be `Player`, and a further property is not
    // enforced.
    EXPECT_TRUE(reasons("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.EnchantedBy").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.EnchantedController").isEmpty());
    EXPECT_FALSE(
        reasons("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.attackedBySourceThisCombat").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ You.EnchantedBy").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedBy.Active").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.SomethingElse").isEmpty());
}

TEST(T5StaticCastRestrict, EffectHostedCasterSuffixIsRead)
{
    // An Effect hosting the static has no printed source of its own: forEffect keeps the suffix.
    const CastRestrictionStatic s = CastRestrictionStatic::forEffect(ScriptAbility::parse(
        QString::fromLatin1("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedController")));
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.casterSuffix, CastRestrictionStatic::CasterSuffix::EnchantedController);
}
