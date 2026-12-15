// Count$LastStateBattlefieldWithFallback <valid>[/Plus.N]: counts the matching permanents on the board.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

CardFacts permanent(bool modified, bool mine)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.modifiedKnown = true;
    c.modified = modified;
    c.youControl = mine;
    return c;
}
} // namespace

TEST(CountLaststateFallbackSpecTest, CountsMatchingPermanentsWithPlusTail)
{
    BoardView board;
    board.battlefield = {permanent(true, true), permanent(true, true), permanent(false, true), permanent(true, false)};
    const CountExpr plain =
        CountExpr::parseAmount("Count$LastStateBattlefieldWithFallback Creature.modified+YouCtrl", {});
    ASSERT_TRUE(plain.isSupported()) << plain.unsupported.join(';').toStdString();
    EXPECT_EQ(plain.evaluate(board), 2);
    const CountExpr plus =
        CountExpr::parseAmount("Count$LastStateBattlefieldWithFallback Creature.modified+YouCtrl/Plus.2", {});
    ASSERT_TRUE(plus.isSupported());
    EXPECT_EQ(plus.evaluate(board), 4);
}

TEST(CountLaststateFallbackSpecTest, EmptyArgumentStaysManual)
{
    EXPECT_FALSE(CountExpr::parseAmount("Count$LastStateBattlefieldWithFallback", {}).isSupported());
}

TEST(CountLaststateFallbackSpecTest, PumpUsingSvarIsSupported)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ -X | NumDef$ -X",
                          "SVar:X:Count$LastStateBattlefieldWithFallback Creature.modified+YouCtrl/Plus.2"));
}
