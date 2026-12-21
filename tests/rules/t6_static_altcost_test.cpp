/** @file t6_static_altcost_test.cpp
 *  @brief T6: more AlternativeCost shapes the server reads: X in the cost (chosen by the payer) and the GainLife pick
 *         that makes each other player gain life. Shapes that need another seam stay manual with their reason.
 *  @ingroup Tests
 */

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AlternativeCostStatic alt(const QString &cost)
{
    return AlternativeCostStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ ") +
                             cost),
        {});
}
} // namespace

TEST(T6StaticAltCost, XInTheCostIsChargedAsThePayerChose)
{
    // Street Spasm's overload cost `X X R R`: the payer announces the spell's X and the server charges each X shard as
    // that much generic mana (the same X-PAID path a printed cost uses).
    const AlternativeCostStatic parsed = alt(QStringLiteral("X X R R"));
    ASSERT_TRUE(parsed.isSupported()) << parsed.reasons.join(", ").toStdString();
    EXPECT_EQ(parsed.cost.mana.xCount(), 2);
    const Cost paid = parsed.cost.withX(3);
    EXPECT_EQ(paid.mana.xCount(), 0);
    EXPECT_EQ(paid.mana.genericAmount(), 6);
}

TEST(T6StaticAltCost, EachOtherPlayerGainsTheLife)
{
    // Reverent Silence / Skyshroud Cutter: `GainLife<6/Player.Other/*>` means every other player gains the life.
    const AlternativeCostStatic parsed = alt(QStringLiteral("GainLife<6/Player.Other/*>"));
    ASSERT_TRUE(parsed.isSupported()) << parsed.reasons.join(", ").toStdString();
    ASSERT_EQ(parsed.picks.size(), 1);
    EXPECT_EQ(parsed.picks[0].kind, AltCostPick::OpponentGainsLife);
    EXPECT_EQ(parsed.picks[0].count, 6);
    EXPECT_TRUE(parsed.picks[0].eachOther);
    EXPECT_TRUE(parsed.cost.parts.isEmpty()) << "the pick leaves the cost the pool pays";
}

TEST(T6StaticAltCost, WhatTheServerCannotPayStaysManual)
{
    const AlternativeCostStatic stranger = alt(QStringLiteral("GainLife<3/Player.Someone>"));
    EXPECT_FALSE(stranger.isSupported());
    EXPECT_TRUE(stranger.reasons.contains(QStringLiteral("cost:GainLife:Player.Someone")))
        << stranger.reasons.join(", ").toStdString();
}

TEST(T6StaticAltCost, RealScriptsReadTheirAltCost)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"r/reverent_silence.txt", "s/skyshroud_cutter.txt", "s/street_spasm.txt"}) {
        QFile f(folder + QLatin1Char('/') + QLatin1String(file));
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(script.faces.value(0));
        ASSERT_FALSE(alts.isEmpty()) << file;
        bool anySupported = false;
        for (const AlternativeCostStatic &parsed : alts) {
            anySupported = anySupported || parsed.isSupported();
        }
        EXPECT_TRUE(anySupported) << file << ": " << alts[0].reasons.join(", ").toStdString();
    }
}
