/** @file t8_292_amount_and_count_reader_smaller_keys_part_p2_test.cpp
 *  @brief T8-292 amount and count reader, smaller keys (part 2): `Count$ValidLibrary Card` (every player's library)
 *         is a supported amount, so a `ChangeNum$ X` search over it is read. Made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

BoardView libraries(bool listed)
{
    BoardView view;
    if (!listed) {
        return view; // the server listed no players
    }
    PlayerStats you;
    you.you = true;
    you.library = 30;
    PlayerStats a;
    a.library = 25;
    PlayerStats b;
    b.library = 7;
    view.playerStats = {you, a, b};
    return view;
}

} // namespace

TEST(AmountCountReaderSmallerKeysP2, ValidLibraryCardSumsEveryLibrary)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$ValidLibrary Card"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(libraries(true)), 62);
}

TEST(AmountCountReaderSmallerKeysP2, ValidLibraryCardUnknownWhenNoPlayersAreListed)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$ValidLibrary Card"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_FALSE(expr.evaluate(libraries(false)).has_value());
}

TEST(AmountCountReaderSmallerKeysP2, OwnLibraryFormStillOwnOnly)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$ValidLibrary Card.YouOwn"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(libraries(true)), 30);
}

TEST(AmountCountReaderSmallerKeysP2, ChangeNumReadsTheLibraryCount)
{
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Card"}};
    const QStringList reasons = checkAbilityLink(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Hidden$ True | Origin$ Library | Destination$ Exile | "
                                            "ChangeType$ Card | ChangeNum$ X | DefinedPlayer$ You")),
        false, &svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("expr:ChangeZone.ChangeNum"))) << reasons.join(',').toStdString();
}
