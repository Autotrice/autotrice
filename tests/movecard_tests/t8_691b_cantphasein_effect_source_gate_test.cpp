/** @file t8_691b_cantphasein_effect_source_gate_test.cpp
 *  @brief T8-691b: an Effect-hosted CantPhaseIn / CantPhaseOut line may be gated on `EffectSource` (canPhase knows the
 *         source); the same gate stays refused for the other table-only readers. Made-up SVars, no real card.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
EffectStaticSpec parseOne(const QString &staticLine, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars = extra;
    svars.insert(QStringLiteral("ST"), staticLine);
    return EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST | "
                                                                       "RememberObjects$ Targeted")),
                                   svars);
}

const QMap<QString, QString> kSvars = {{QStringLiteral("Src"), QStringLiteral("Count$Valid Card.EffectSource")}};
} // namespace

TEST(T8CantPhaseInEffectSourceGate, EffectSourceGateIsReadForPhasing)
{
    for (const char *mode : {"CantPhaseIn", "CantPhaseOut"}) {
        const EffectStaticSpec spec =
            parseOne(QStringLiteral("Mode$ %1 | ValidCard$ Card.IsRemembered | CheckSVar$ Src | SVarCompare$ GE1")
                         .arg(QLatin1String(mode)),
                     kSvars);
        EXPECT_TRUE(spec.supported()) << mode << ": " << spec.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST(T8CantPhaseInEffectSourceGate, EffectSourceGateStaysRefusedForOtherModes)
{
    const EffectStaticSpec spec = parseOne(
        QStringLiteral("Mode$ CantSacrifice | ValidCard$ Card.IsRemembered | CheckSVar$ Src | SVarCompare$ GE1"),
        kSvars);
    EXPECT_FALSE(spec.supported());
}

TEST(T8CantPhaseInEffectSourceGate, OtherUnreadablePiecesStayRefusedForPhasing)
{
    const QMap<QString, QString> chosen = {{QStringLiteral("Src"), QStringLiteral("Count$Valid Card.ChosenType")}};
    const EffectStaticSpec spec = parseOne(
        QStringLiteral("Mode$ CantPhaseIn | ValidCard$ Card.IsRemembered | CheckSVar$ Src | SVarCompare$ GE1"), chosen);
    EXPECT_FALSE(spec.supported());
}
