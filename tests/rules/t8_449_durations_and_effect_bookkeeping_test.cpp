// t8-449: re-bucketed leftovers: durations and effect bookkeeping. An Effect's `SetChosenNumber$` number read by a
// selector the static appliers evaluate (`Creature.cmcEQChosen`, `Creature.powerLEX` with `X:Count$ChosenNumber`),
// and a combat restriction whose X is that number. Scripts are made-up cards unless a test names a real one.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList effectReasons(const char *link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)), svars).reasons;
}

bool hasReason(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_449DurationsAndEffectBookkeeping, ChosenNumberSelectorIsAReader)
{
    // Droning Bureaucrats: `Affected$ Creature.cmcEQChosen` reads the number the Effect stamped.
    const QMap<QString, QString> svars = {
        {QStringLiteral("NoCombat"),
         QStringLiteral("Mode$ Continuous | Affected$ Creature.cmcEQChosen | AddHiddenKeyword$ CARDNAME can't "
                        "attack or block.")},
    };
    const QStringList reasons =
        effectReasons("DB$ Effect | Cost$ X T | StaticAbilities$ NoCombat | SetChosenNumber$ 2", svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_449DurationsAndEffectBookkeeping, ChosenNumberXSelectorIsAReader)
{
    // Rumbling Ruin: `ValidCard$ Creature.OppCtrl+powerLEX` with `X:Count$ChosenNumber`.
    const QMap<QString, QString> svars = {
        {QStringLiteral("KWPump"), QStringLiteral("Mode$ CantBlock | ValidCard$ Creature.OppCtrl+powerLEX")},
        {QStringLiteral("X"), QStringLiteral("Count$ChosenNumber")},
    };
    const QStringList reasons = effectReasons("DB$ Effect | StaticAbilities$ KWPump | SetChosenNumber$ 2", svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_449DurationsAndEffectBookkeeping, LandPlayAmountIsAReader)
{
    // Nahiri's Lithoforming: the extra land plays are the number the Effect stamped, read since #4093.
    const QMap<QString, QString> svars = {
        {QStringLiteral("PlayMoreLand"), QStringLiteral("Mode$ Continuous | Affected$ You | AdjustLandPlays$ Z")},
        {QStringLiteral("Z"), QStringLiteral("Count$ChosenNumber")},
    };
    const QStringList reasons = effectReasons("DB$ Effect | StaticAbilities$ PlayMoreLand | SetChosenNumber$ 2", svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_449DurationsAndEffectBookkeeping, SelectorThatDoesNotReadTheNumberIsNotAReader)
{
    // The static reads the number as a power bonus, not in its selector, so nothing the server runs reads it.
    const QMap<QString, QString> svars = {
        {QStringLiteral("Grow"), QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ Z")},
        {QStringLiteral("Z"), QStringLiteral("Count$ChosenNumber")},
    };
    const QStringList reasons = effectReasons("DB$ Effect | StaticAbilities$ Grow | SetChosenNumber$ 2", svars);
    EXPECT_TRUE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_449DurationsAndEffectBookkeeping, ValidSelectorReadsTheChosenNumber)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ChosenNumber")}};
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Creature.cmcEQChosen")).readsChosenNumber({}));
    EXPECT_TRUE(
        ValidSelector::parseWithSVars(QStringLiteral("Creature.OppCtrl+powerLEX"), &svars).readsChosenNumber(svars));
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Creature.YouCtrl")).readsChosenNumber({}));
    // X bound to something else is not the chosen number.
    const QMap<QString, QString> other = {{QStringLiteral("X"), QStringLiteral("Count$CardPower")}};
    EXPECT_FALSE(ValidSelector::parseWithSVars(QStringLiteral("Creature.powerLEX"), &other).readsChosenNumber(other));
}

TEST(T8_449DurationsAndEffectBookkeeping, CantBlockChosenNumberXIsReadable)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ChosenNumber")}};
    const CombatRestriction chosen = CombatRestriction::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantBlock | ValidCard$ Creature.OppCtrl+powerLEX")), svars);
    EXPECT_TRUE(chosen.isSupported());
    EXPECT_TRUE(chosen.unreadableX(svars).isEmpty()) << chosen.unreadableX(svars).join(',').toStdString();

    // A definition the reader can't evaluate is still reported.
    const QMap<QString, QString> unknown = {{QStringLiteral("X"), QStringLiteral("Count$SomethingElse")}};
    const CombatRestriction rest = CombatRestriction::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantBlock | ValidCard$ Creature.OppCtrl+powerLEX")), unknown);
    EXPECT_FALSE(rest.unreadableX(unknown).isEmpty());
}

TEST(T8_449DurationsAndEffectBookkeeping, TriggeredPlayersAttackedTargetAmountIsTheAttackedPlayerCount)
{
    // Commander Liara Portyr: `X:TriggeredPlayersAttackedTarget$Amount` is the number of players the declaration
    // attacked, the same count as PlayerCountPropertyYou$OpponentsAttackedThisCombat.
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("TriggeredPlayersAttackedTarget$Amount"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.triggerOpponentsAttackedCount = 3;
    EXPECT_EQ(expr.evaluate(board), 3);
    EXPECT_FALSE(expr.evaluate(BoardView()).has_value()); // no declaration record: stays unknown
}

TEST(T8_449DurationsAndEffectBookkeeping, ChosenNumberAmountFromTriggeredPlayersAttackedIsComputable)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("X"), QStringLiteral("TriggeredPlayersAttackedTarget$Amount")}};
    // No reader here, so the reader reason stays; the amount is the one this checks.
    EXPECT_FALSE(
        hasReason(effectReasons("DB$ Effect | SetChosenNumber$ X", svars), "param:Effect.SetChosenNumber.amount"));
}
