/** @file t8_164_rest_of_other_static_modes_3_small_test.cpp
 *  @brief IGNORE-PROTECTION: an Effect-hosted `Mode$ IgnoreShroud` / `IgnoreHexproof` is read (Autumn Willow,
 *         Detection Tower); a printed one or an unreadable form stays manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
EffectStaticSpec hosted(const QString &link, const QString &staticLine)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), {{QStringLiteral("ST"), staticLine}});
}
} // namespace

TEST(T8IgnoreProtection, ParsesShroudOnTheEffectSourceForARememberedActivator)
{
    const IgnoreProtectionStatic s = IgnoreProtectionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ IgnoreShroud | Activator$ Player.IsRemembered | ValidEntity$ Card.EffectSource")));
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(',').toStdString();
    EXPECT_FALSE(s.hexproof);
    EXPECT_TRUE(s.effectSource);
    EXPECT_TRUE(s.rememberedActivator);
    EXPECT_FALSE(s.hasPlayer);
}

TEST(T8IgnoreProtection, ParsesHexproofOnOpponentsAndTheirCreatures)
{
    const IgnoreProtectionStatic s = IgnoreProtectionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ IgnoreHexproof | Activator$ You | ValidEntity$ Opponent,Creature.OppCtrl")));
    ASSERT_TRUE(s.isSupported()) << s.reasons.join(',').toStdString();
    EXPECT_TRUE(s.hexproof);
    EXPECT_TRUE(s.hasCard);
    EXPECT_TRUE(s.playerMatches(false));
    EXPECT_FALSE(s.playerMatches(true));
    EXPECT_TRUE(s.activatorMatches(true));
    EXPECT_FALSE(s.activatorMatches(false));
}

TEST(T8IgnoreProtection, UnreadableFormsAreReasons)
{
    EXPECT_FALSE(
        IgnoreProtectionStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ IgnoreShroud"))).isSupported());
    EXPECT_FALSE(IgnoreProtectionStatic::parse(
                     ScriptAbility::parse(QStringLiteral("Mode$ IgnoreShroud | ValidEntity$ Creature | Bogus$ 1")))
                     .isSupported());
    EXPECT_FALSE(IgnoreProtectionStatic::parse(ScriptAbility::parse(QStringLiteral(
                                                   "Mode$ IgnoreShroud | Activator$ Nobody | ValidEntity$ Creature")))
                     .isSupported());
}

TEST(T8IgnoreProtection, EffectHostedDetectionTowerFormIsSupported)
{
    const EffectStaticSpec spec =
        hosted(QStringLiteral("DB$ Effect | StaticAbilities$ ST"),
               QStringLiteral("Mode$ IgnoreHexproof | Activator$ You | ValidEntity$ Opponent,Creature.OppCtrl"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(',').toStdString();
}

TEST(T8IgnoreProtection, EffectHostedAutumnWillowFormNeedsTheRememberedPlayer)
{
    const QString line =
        QStringLiteral("Mode$ IgnoreShroud | Activator$ Player.IsRemembered | ValidEntity$ Card.EffectSource");
    const EffectStaticSpec spec = hosted(
        QStringLiteral("DB$ Effect | StaticAbilities$ ST | RememberObjects$ TargetedPlayer | ValidTgts$ Player | "
                       "Duration$ UntilHostLeavesPlayOrEOT"),
        line);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(',').toStdString();
    // Nothing remembered: the activator can't be read, so it stays manual.
    const EffectStaticSpec bare = hosted(QStringLiteral("DB$ Effect | StaticAbilities$ ST"), line);
    EXPECT_FALSE(bare.supported());
}

TEST(T8IgnoreProtection, PrintedRememberedActivatorStaysManual)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                       "S:Mode$ IgnoreHexproof | Activator$ Player.IsRemembered | ValidEntity$ Opponent\n"));
    const FaceSupport s = checkSupport(script.faces[0]);
    EXPECT_TRUE(s.vetoedByStatic);
    bool named = false;
    for (const QString &why : s.vetoReasons) {
        named = named || why.contains(QLatin1String("IgnoreHexproof"));
    }
    EXPECT_TRUE(named) << s.vetoReasons.join(',').toStdString();
}
