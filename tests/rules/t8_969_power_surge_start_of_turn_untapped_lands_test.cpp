// T8-969: TriggeredPlayer$NumPowerSurgeLands reads the untapped lands that player controlled as their turn began
// (Power Surge), recorded on the turn history after the untap step.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
const char *kPowerSurge =
    "Name:Power Surge\nManaCost:2 R\nTypes:Enchantment\n"
    "S:Mode$ Continuous | Affected$ Land | AddSVar$ AITap | Description$ x\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigDamage | "
    "TriggerDescription$ x\n"
    "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ X\n"
    "SVar:X:TriggeredPlayer$NumPowerSurgeLands\n"
    "SVar:AITap:Number$1\n";
} // namespace

TEST(T8969PowerSurge, CardIsNotRefusedForTheCountTag)
{
    const auto script = CardScript::parse(QString::fromLatin1(kPowerSurge));
    const auto support = checkSupport(script.faces.first());
    QStringList all = support.vetoReasons;
    for (const auto &ab : support.abilities) {
        all += ab.reasons;
    }
    EXPECT_FALSE(all.join(' ').contains(QLatin1String("NumPowerSurgeLands"))) << all.join(' ').toStdString();
}

TEST(T8969PowerSurge, ReadsTheTriggeredPlayersTurnStartUntappedLands)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredPlayer$NumPowerSurgeLands", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    board.triggeredPlayerId = 2;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    // Only the active player's count is recorded: anyone else reads 0.
    history->untappedLandsAtTurnStart = {{1, 4}};
    EXPECT_EQ(expr.evaluate(board), 0);
    history->untappedLandsAtTurnStart = {{1, 4}, {2, 3}};
    EXPECT_EQ(expr.evaluate(board), 3);
    board.triggeredPlayerId = 1;
    EXPECT_EQ(expr.evaluate(board), 4);
}
