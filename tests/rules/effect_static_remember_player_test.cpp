/** @file effect_static_remember_player_test.cpp
 *  @brief `RememberObjects$ TriggeredPlayer` on an Effect: the link remembers a player instead of a
 *         card, read by its own static as `ControlledBy Remembered`. Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}
} // namespace

TEST(EffectStaticRememberPlayer, TriggeredPlayerWithControlledByRememberedIsSupported)
{
    const QMap<QString, QString> svars{{"STCantAttack", "Mode$ CantAttack | ValidCard$ Creature.ControlledBy Remembered"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | RememberObjects$ TriggeredPlayer | StaticAbilities$ STCantAttack", svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("TriggeredPlayer"));
}

TEST(EffectStaticRememberPlayer, ControlledByRememberedWithoutTriggeredPlayerStaysManual)
{
    const QMap<QString, QString> svars{{"STCantAttack", "Mode$ CantAttack | ValidCard$ Creature.ControlledBy Remembered"}};
    const EffectStaticSpec spec = parse("DB$ Effect | StaticAbilities$ STCantAttack", svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:remembered"))) << spec.reasons.join(",").toStdString();
}

TEST(EffectStaticRememberPlayer, IsRememberedWithTriggeredPlayerStaysManual)
{
    // TriggeredPlayer remembers a player, not a card: a static reading IsRemembered has nothing to read.
    const QMap<QString, QString> svars{{"STPump", "Mode$ Continuous | Affected$ Creature.IsRemembered | AddPower$ 1"}};
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ TriggeredPlayer | StaticAbilities$ STPump", svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:remembered"))) << spec.reasons.join(",").toStdString();
}

TEST(EffectStaticRememberPlayer, ExileOnMovedWithTriggeredPlayerStaysManual)
{
    const QMap<QString, QString> svars{{"STCantAttack", "Mode$ CantAttack | ValidCard$ Creature.ControlledBy Remembered"}};
    const EffectStaticSpec spec = parse(
        "DB$ Effect | RememberObjects$ TriggeredPlayer | ExileOnMoved$ Battlefield | StaticAbilities$ STCantAttack",
        svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.ExileOnMoved.remembers-player")))
        << spec.reasons.join(",").toStdString();
}
