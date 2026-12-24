/** @file t8_296_amount_and_count_reader_smaller_keys_part_p1_v2_test.cpp
 *  @brief T8-296 (part 1): the board-flag count heads `Count$Initiative.A.B` and `Count$UrzaLands.A.B` read through
 *         CountExpr, so a mana ability whose `Amount$` is such an SVar (Sarevok's Tome, the Urza lands) is supported.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

CardFacts land(const QStringList &types, bool mine = true)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    card.youControl = mine;
    return card;
}

QStringList manaReasons(const QString &amount, const QString &svar)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), svar}};
    const rules::ScriptAbility ability = rules::ScriptAbility::parse(
        QStringLiteral("AB$ Mana | Cost$ T | Produced$ C | Amount$ %1").arg(amount));
    return rules::checkAbilityLink(ability, false, &svars);
}

std::optional<int> eval(const QString &text, const BoardView &view)
{
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), {{QStringLiteral("X"), text}});
    EXPECT_TRUE(expr.isSupported()) << text.toStdString() << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(view);
}

} // namespace

TEST(T8_296AmountReaderP1, InitiativeHeadPicksTheBranch)
{
    BoardView view;
    EXPECT_EQ(eval(QStringLiteral("Count$Initiative.2.1"), view), std::nullopt); // not tracked: stays unknown
    view.youHaveInitiative = true;
    EXPECT_EQ(eval(QStringLiteral("Count$Initiative.2.1"), view), 2);
    view.youHaveInitiative = false;
    EXPECT_EQ(eval(QStringLiteral("Count$Initiative.2.1"), view), 1);
}

TEST(T8_296AmountReaderP1, UrzaLandsNeedsAllThree)
{
    BoardView view;
    view.battlefield = {land({"Land", "Urza's", "Mine"}), land({"Land", "Urza's", "Tower"})};
    EXPECT_EQ(eval(QStringLiteral("Count$UrzaLands.2.1"), view), 1);
    view.battlefield.append(land({"Land", "Urza's", "Power-Plant"}, false)); // an opponent's does not count
    EXPECT_EQ(eval(QStringLiteral("Count$UrzaLands.2.1"), view), 1);
    view.battlefield.append(land({"Land", "Urza's", "Power-Plant"}));
    EXPECT_EQ(eval(QStringLiteral("Count$UrzaLands.2.1"), view), 2);
}

TEST(T8_296AmountReaderP1, ManaAbilityAmountIsSupported)
{
    EXPECT_TRUE(manaReasons(QStringLiteral("X"), QStringLiteral("Count$UrzaLands.2.1")).isEmpty());
    EXPECT_TRUE(manaReasons(QStringLiteral("X"), QStringLiteral("Count$Initiative.2.1")).isEmpty());
}
