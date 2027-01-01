/** @file t8_carry_damage_double_effect_replacement_test.cpp
 *  @brief An Effect holding a DamageDone doubling line over a remembered player and the permanents they control
 *         (Lightning, Army of One's "Stagger"). Made-up SVar names.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
const char *kLink = "DB$ Effect | ReplacementEffects$ Dbl | RememberObjects$ TriggeredTarget | "
                    "Duration$ UntilYourNextTurn";

QMap<QString, QString> svars(const QString &target)
{
    return {{"Dbl", "Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card,Emblem | ValidTarget$ " + target +
                        " | ReplaceWith$ Twice | Description$ Double it."},
            {"Twice", "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ DblX"},
            {"DblX", "ReplaceCount$DamageAmount/Twice"}};
}

EffectStaticSpec parse(const QString &target)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(QString::fromLatin1(kLink)), svars(target));
}
} // namespace

TEST(DamageDoubleEffect, RememberedPlayerAndTheirPermanentsIsSupported)
{
    const EffectStaticSpec spec = parse("Player.IsRemembered,Permanent.ControlledBy Player.IsRemembered");
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.replacements.size(), 1);
    // TriggeredTarget names the damaged player here, so the server must not route it as a card.
    EXPECT_TRUE(spec.remembersPlayer);
    EXPECT_FALSE(spec.remembersCards);
}

TEST(DamageDoubleEffect, RememberedPlayerOnlyIsSupported)
{
    const EffectStaticSpec spec = parse("Player.IsRemembered");
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(DamageDoubleEffect, UnrelatedTargetStaysManual)
{
    const EffectStaticSpec spec = parse("Player.IsRemembered,Permanent.ControlledBy Player.Opponent");
    EXPECT_FALSE(spec.supported());
}

TEST(DamageDoubleEffect, LineReadsTheRememberedPlayersOrTheirPermanents)
{
    const QMap<QString, QString> vars = svars("Player.IsRemembered,Permanent.ControlledBy Player.IsRemembered");
    const EffectReplacementLine read = effectReplacementLine(vars.value("Dbl"), vars);
    EXPECT_TRUE(read.targetOrControllerRemembered);
    EXPECT_EQ(read.line.param(QStringLiteral("ValidTarget")), QStringLiteral("Player,Permanent"));
}
