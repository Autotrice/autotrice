// Continuous statics gated by CheckSVar/SVarCompare on a Count SVar (devotion gods).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
/// A made-up god whose static reads SVar X (a Count$ expression) against @p compare.
FaceSupport godSupport(const QString &expr, const QString &compare, const QString &gate = QStringLiteral("X"))
{
    const QString text = QStringLiteral("Name:Test God\nManaCost:2 G W\nTypes:Legendary Enchantment Creature God\n"
                                        "PT:6/5\nK:Indestructible\n"
                                        "S:Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | "
                                        "CheckSVar$ %1 | SVarCompare$ %2\nSVar:X:%3\n")
                             .arg(gate, compare, expr);
    return checkSupport(CardScript::parse(text).faces[0]);
}

StaticCondition conditionOf(const QString &compare, const QString &gate = QStringLiteral("X"))
{
    return StaticCondition::parse(ScriptAbility::parse(
        QStringLiteral(
            "Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | CheckSVar$ %1 | SVarCompare$ %2")
            .arg(gate, compare)));
}

CardFacts permanent(const QString &cost, bool mine = true)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Enchantment")};
    f.youControl = mine;
    f.manaCostKnown = true;
    f.manaCost = cost;
    return f;
}

Match holdsWith(const StaticCondition &c, const BoardView &board, const QMap<QString, QString> &svars)
{
    return c.evaluate(c.measure(board, svars));
}
} // namespace

TEST(ContinuousChecksvarSpecTest, DevotionDualGodIsSupported)
{
    for (const char *compare : {"LT7", "GE7", "EQ7", "GT7", "LE7", "NE7"}) {
        const FaceSupport s =
            godSupport(QStringLiteral("Count$DevotionDual.Green.White"), QString::fromLatin1(compare));
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << compare << ": " << QStringList(s.vetoReasons).join(", ").toStdString();
    }
}

TEST(ContinuousChecksvarSpecTest, DevotionSingleColourGodIsSupported)
{
    for (const char *expr : {"Count$Devotion.Green", "Count$Devotion.White", "Count$Devotion.Black"}) {
        const FaceSupport s = godSupport(QString::fromLatin1(expr), QStringLiteral("LT5"));
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << expr;
    }
}

TEST(ContinuousChecksvarSpecTest, CountExpressionAsTheGateItself)
{
    // CheckSVar$ may also carry the Count$ expression directly instead of naming an SVar.
    const FaceSupport s =
        godSupport(QStringLiteral("Number$0"), QStringLiteral("LT7"), QStringLiteral("Count$DevotionDual.Green.White"));
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << QStringList(s.vetoReasons).join(", ").toStdString();

    // And the gate evaluates the devotion itself, with no SVar behind it.
    const StaticCondition gate = conditionOf(QStringLiteral("LT7"), QStringLiteral("Count$DevotionDual.Green.White"));
    ASSERT_TRUE(gate.isSupported());
    BoardView board;
    board.battlefield = {permanent(QStringLiteral("G G W W")), permanent(QStringLiteral("G G W"))};
    EXPECT_EQ(holdsWith(gate, board, {}), Match::No);
    board.battlefield.removeLast();
    EXPECT_EQ(holdsWith(gate, board, {}), Match::Yes);
}

TEST(ContinuousChecksvarSpecTest, UnreadableCountStaysManual)
{
    const FaceSupport s = godSupport(QStringLiteral("Count$Devotion.Chartreuse"), QStringLiteral("LT7"));
    EXPECT_FALSE(s.vetoReasons.isEmpty());
    const FaceSupport missing =
        godSupport(QStringLiteral("Count$Devotion.Green"), QStringLiteral("LT7"), QStringLiteral("Nowhere"));
    EXPECT_FALSE(missing.vetoReasons.isEmpty());
    const FaceSupport badCompare = godSupport(QStringLiteral("Count$Devotion.Green"), QStringLiteral("ZZ7"));
    EXPECT_FALSE(badCompare.vetoReasons.isEmpty());
}

TEST(ContinuousChecksvarSpecTest, GateFollowsTheDevotionCount)
{
    const QMap<QString, QString> svars = {{"X", "Count$DevotionDual.Green.White"}};
    const StaticCondition lt7 = conditionOf(QStringLiteral("LT7"));
    ASSERT_TRUE(lt7.isSupported());
    EXPECT_TRUE(lt7.unmeasurable(svars).isEmpty());

    BoardView board;
    board.battlefield = {permanent(QStringLiteral("2 G W")),
                         permanent(QStringLiteral("1 G G"))}; // devotion 4 (coloured pips only)
    EXPECT_EQ(holdsWith(lt7, board, svars), Match::Yes);      // below 7: the static applies (it is no creature)

    board.battlefield.append(permanent(QStringLiteral("G G W W"))); // devotion 8
    EXPECT_EQ(holdsWith(lt7, board, svars), Match::No); // devotion reached: the static drops, it is a creature

    board.battlefield.removeLast(); // the permanent leaves: back to 4, the static applies again
    EXPECT_EQ(holdsWith(lt7, board, svars), Match::Yes);
}

TEST(ContinuousChecksvarSpecTest, OpponentsPermanentsAndOffColoursDoNotCount)
{
    const QMap<QString, QString> svars = {{"X", "Count$DevotionDual.Green.White"}};
    BoardView board;
    board.battlefield = {permanent(QStringLiteral("G G G G G G G G"), false),
                         permanent(QStringLiteral("B B B B B B B"))};
    EXPECT_EQ(holdsWith(conditionOf(QStringLiteral("LT7")), board, svars), Match::Yes);
    EXPECT_EQ(holdsWith(conditionOf(QStringLiteral("EQ0")), board, svars), Match::Yes);
}

TEST(ContinuousChecksvarSpecTest, EveryOperatorOnADevotionCount)
{
    const QMap<QString, QString> svars = {{"X", "Count$Devotion.Green"}};
    BoardView board;
    board.battlefield = {permanent(QStringLiteral("G G G")), permanent(QStringLiteral("1 G G G G"))}; // 7 green
    const struct
    {
        const char *compare;
        Match expected;
    } cases[] = {{"GE7", Match::Yes}, {"GT7", Match::No},  {"LE7", Match::Yes},
                 {"LT7", Match::No},  {"EQ7", Match::Yes}, {"NE7", Match::No}};
    for (const auto &t : cases) {
        EXPECT_EQ(holdsWith(conditionOf(QString::fromLatin1(t.compare)), board, svars), t.expected) << t.compare;
    }
}

TEST(ContinuousChecksvarSpecTest, UnknownManaCostIsUnknownNotZero)
{
    const QMap<QString, QString> svars = {{"X", "Count$Devotion.Green"}};
    BoardView board;
    CardFacts unknown = permanent(QStringLiteral("G"));
    unknown.manaCostKnown = false;
    board.battlefield = {unknown};
    EXPECT_EQ(holdsWith(conditionOf(QStringLiteral("LT7")), board, svars), Match::Unknown);
}
