/** @file t8_242_amount_and_count_reader_smaller_keys_part_p2_test.cpp
 *  @brief T8-242 (part 2): the amount and count reader reads two more names --
 *         `Count$wasCastFromYourHand.A.B` (See the Truth's Dig `ChangeNum$`) and the
 *         `PlayerCountRememberedController$` set (Tempt with Mayhem's `Amount$`).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CountExpr;

namespace
{

CountExpr parse(const char *text)
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr;
}

} // namespace

// See the Truth: `Count$wasCastFromYourHand.1.3` puts one card into hand from hand, all three otherwise. The
// existing `wasCastFromYourHandByYou` spelling reads the same fact.
TEST(T8_242AmountAndCountReaderSmallerKeysPartP2, WasCastFromYourHand)
{
    const CountExpr expr = parse("Count$wasCastFromYourHand.1.3");
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // not cast, or a manual cast: no guess
    board.castFromHand = true;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.castFromHand = false;
    EXPECT_EQ(expr.evaluate(board), 3);
    // The longer spelling keeps working.
    BoardView byYou;
    byYou.castFromHand = true;
    EXPECT_EQ(parse("Count$wasCastFromYourHandByYou.2.0").evaluate(byYou), 2);
}

// The Dig gate accepts it: See the Truth's `ChangeNum$ X` with `SVar:X:Count$wasCastFromYourHand.1.3`.
TEST(T8_242AmountAndCountReaderSmallerKeysPartP2, DigChangeNumReadsCastFromHand)
{
    rules::CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$wasCastFromYourHand.1.3"));
    const rules::ScriptAbility dig =
        rules::ScriptAbility::parse(QStringLiteral("SP$ Dig | DigNum$ 3 | ChangeNum$ X | DestinationZone$ Hand"));
    const rules::TriggerScope scope = rules::triggerScopeFor(rules::TriggerSpec::Event::SpellCast);
    const QStringList reasons = rules::checkAbilityChain(face, dig, scope);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Tempt with Mayhem: `SVar:X:PlayerCountRememberedController$Amount/Plus.1` is one plus the number of opponents
// who copied the spell (the controllers of the remembered copies).
TEST(T8_242AmountAndCountReaderSmallerKeysPartP2, PlayerCountRememberedController)
{
    const CountExpr expr = parse("PlayerCountRememberedController$Amount/Plus.1");
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no remembered players: no guess
    board.rememberedPlayerIds = QList<int>{2, 3};
    EXPECT_EQ(expr.evaluate(board), 3);
    board.rememberedPlayerIds = QList<int>{};
    EXPECT_EQ(expr.evaluate(board), 1);
}

// The CopySpellAbility amount gate accepts it: Tempt with Mayhem's `Amount$ X`.
TEST(T8_242AmountAndCountReaderSmallerKeysPartP2, CopySpellAmountReadsRememberedControllers)
{
    rules::CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("PlayerCountRememberedController$Amount/Plus.1"));
    const rules::ScriptAbility copy = rules::ScriptAbility::parse(
        QStringLiteral("DB$ CopySpellAbility | ValidTgts$ Instant | Amount$ X | MayChooseTarget$ True"));
    const QStringList reasons =
        rules::checkAbilityChain(face, copy, rules::triggerScopeFor(rules::TriggerSpec::Event::SpellCast));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}
