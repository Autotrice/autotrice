// t8-320 cost parts: unless cost (part 4): Sac<1/CARDNAME>, Sac+PayLife+Draw targetedBy, Waterbend, X for any
// player, tapXType for an opponent. Scripts are made-up cards in Forge syntax shaped like the real ones.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
UnlessSpec specOf(const QString &cost,
                  const QString &payer,
                  const QString &link = QStringLiteral("DB$ Draw"),
                  const QMap<QString, QString> &svars = {})
{
    return UnlessSpec::parse(ScriptAbility::parse(link + QStringLiteral(" | UnlessCost$ ") + cost +
                                                  QStringLiteral(" | UnlessPayer$ ") + payer),
                             &svars);
}
} // namespace

TEST(T8320CostPartsUnlessCostP4, TapXTypeByOpponent)
{
    const UnlessSpec spec = specOf(QStringLiteral("tapXType<1/Creature>"), QStringLiteral("Player.Opponent"),
                                   QStringLiteral("DB$ Tap | Defined$ Self"));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
}

TEST(T8320CostPartsUnlessCostP4, SacSourceByTriggeredPlayer)
{
    // Town-Razer Tyrant's granted upkeep trigger: the land's controller (the triggered player) sacrifices it.
    const UnlessSpec spec = specOf(QStringLiteral("Sac<1/CARDNAME>"), QStringLiteral("TriggeredPlayer"),
                                   QStringLiteral("DB$ DealDamage | Defined$ You | NumDmg$ 2"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Triggering);
    EXPECT_EQ(spec.part.kind, QStringLiteral("Sac"));
    // Any other payer still can't sacrifice a permanent it does not control.
    EXPECT_FALSE(
        specOf(QStringLiteral("Sac<1/CARDNAME>"), QStringLiteral("Player.Opponent"), QStringLiteral("DB$ DealDamage"))
            .isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("Sac<1/CARDNAME>"), QStringLiteral("Player"), QStringLiteral("DB$ DealDamage"))
                     .isSupported());
}

TEST(T8320CostPartsUnlessCostP4, VariableXAnyPlayer)
{
    // Soul Strings: `UnlessCost$ X` with `SVar:X:Count$xPaid`, any player may pay.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$xPaid")}};
    const UnlessSpec spec =
        specOf(QStringLiteral("X"), QStringLiteral("Player"), QStringLiteral("DB$ ChangeZone"), svars);
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.variable);
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Any);
    // CR 608.2b: with a target the question would be asked before the targets are checked, so it stays manual.
    EXPECT_FALSE(specOf(QStringLiteral("X"), QStringLiteral("Player"),
                        QStringLiteral("DB$ ChangeZone | ValidTgts$ Creature.YouCtrl"), svars)
                     .isSupported());
}

TEST(T8320CostPartsUnlessCostP4, StillManualForms)
{
    // Draw<N/Player.targetedBy> beside other parts needs the targeted player's library checked; it is not paid by the
    // server yet. t8-1037: a literal generic Waterbend<N> the caster pays is now supported (taps pay {1} each).
    const UnlessSpec waterbend =
        specOf(QStringLiteral("Waterbend<2>"), QStringLiteral("You"), QStringLiteral("DB$ Discard"));
    EXPECT_TRUE(waterbend.isSupported()) << waterbend.unsupported.join(",").toStdString();
    EXPECT_EQ(waterbend.waterbend, 2);
    EXPECT_FALSE(
        specOf(QStringLiteral("Waterbend<X>"), QStringLiteral("You"), QStringLiteral("DB$ Discard")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("Sac<3/Creature> PayLife<3> Draw<3/Player.targetedBy>"), QStringLiteral("You"),
                        QStringLiteral("DB$ Sacrifice"))
                     .isSupported());
}
