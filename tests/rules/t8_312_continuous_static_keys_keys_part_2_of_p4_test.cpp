// Continuous static keys (part 2 of 3, part 4 of 4): a presence gate over a zone the board only knows by
// size is measured from that size. The library gate of Living Conundrum
// (`IsPresent$ Card.YouOwn | PresentZone$ Library | PresentCompare$ EQ0`) is read like the hand gate is
// from the hand size; zones the board cannot see (the stack) stay manual and keep their reason.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

StaticCondition gateOf(const QString &line)
{
    return StaticCondition::parseParams(ScriptAbility::parse(line));
}

PlayerStats player(bool you, int library)
{
    PlayerStats stats;
    stats.you = you;
    stats.library = library;
    return stats;
}
} // namespace

TEST(T8_312ContinuousStaticKeysPart2, LivingConundrumsLibraryGateIsRead)
{
    // Living Conundrum: "as long as there are no cards in your library, CARDNAME has base P/T 10/10 and
    // flying and vigilance". The library gate is now measured, so the P/T and keyword layers are read too.
    const QString line =
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | IsPresent$ Card.YouOwn | PresentZone$ Library | "
                       "PresentCompare$ EQ0 | SetPower$ 10 | SetToughness$ 10 | AddKeyword$ Flying & Vigilance");
    const QStringList veto = vetoOf(line);
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(line), {}).kind, PtStatic::Set);
}

TEST(T8_312ContinuousStaticKeysPart2, AYouOwnLibraryGateCountsYourLibrarySize)
{
    const StaticCondition gate = gateOf(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Self | IsPresent$ Card.YouOwn | PresentZone$ Library | "
                       "PresentCompare$ EQ0"));
    ASSERT_TRUE(gate.isSupported()) << gate.reasons.join(',').toStdString();
    BoardView board;
    board.playerStats = {player(true, 2), player(false, 5)};
    EXPECT_EQ(gate.evaluate(gate.measure(board, {})), Match::No);
    board.playerStats = {player(true, 0), player(false, 5)};
    EXPECT_EQ(gate.evaluate(gate.measure(board, {})), Match::Yes);
    // Without the player numbers the size is unknown, not zero.
    EXPECT_EQ(gate.evaluate(gate.measure(BoardView{}, {})), Match::Unknown);
}

TEST(T8_312ContinuousStaticKeysPart2, ABareCardLibraryGateCountsEveryPlayersLibrary)
{
    const StaticCondition gate =
        gateOf(QStringLiteral("Mode$ Continuous | Affected$ Card.Self | IsPresent$ Card | PresentZone$ Library | "
                              "PresentCompare$ GE2"));
    ASSERT_TRUE(gate.isSupported()) << gate.reasons.join(',').toStdString();
    BoardView board;
    board.playerStats = {player(true, 1), player(false, 1)};
    EXPECT_EQ(gate.evaluate(gate.measure(board, {})), Match::Yes);
    board.playerStats = {player(true, 1), player(false, 0)};
    EXPECT_EQ(gate.evaluate(gate.measure(board, {})), Match::No);
}

TEST(T8_312ContinuousStaticKeysPart2, ALibraryGateOnATypedSelectorStaysManual)
{
    // A library is hidden: only the selector forms whose match is decided by ownership/control are counted.
    const StaticCondition gate =
        gateOf(QStringLiteral("Mode$ Continuous | Affected$ Card.Self | IsPresent$ Creature | PresentZone$ Library"));
    EXPECT_FALSE(gate.isSupported());
    EXPECT_TRUE(gate.reasons.contains(QStringLiteral("zone:Library"))) << gate.reasons.join(',').toStdString();
}

TEST(T8_312ContinuousStaticKeysPart2, AStackPresenceGateStaysManual)
{
    // Molten Disaster: `IsPresent$ Card.Self+kicked | PresentZone$ Stack`. The static measure board does
    // not carry the stack, so the zone keeps its reason.
    const StaticCondition gate = gateOf(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Self | IsPresent$ Card.Self+kicked | PresentZone$ Stack"));
    EXPECT_FALSE(gate.isSupported());
    EXPECT_TRUE(gate.reasons.contains(QStringLiteral("zone:Stack"))) << gate.reasons.join(',').toStdString();
}

TEST(T8_312ContinuousStaticKeysPart2, UnlockedDoorsCountsTheRoomsYouControl)
{
    const CountExpr count = CountExpr::parseAmount(QStringLiteral("Count$UnlockedDoors"), {});
    ASSERT_TRUE(count.isSupported());
    BoardView board;
    CardFacts room;
    room.youControl = true;
    room.unlockedDoorsKnown = true;
    room.unlockedDoors = 1;
    CardFacts otherRoom = room;
    otherRoom.unlockedDoors = 2;
    CardFacts theirs = room;
    theirs.youControl = false;
    board.battlefield = {room, otherRoom, theirs};
    EXPECT_EQ(count.evaluate(board), 3);
    // One permanent you control whose doors the server did not record makes the count unknown.
    CardFacts unknownRoom;
    unknownRoom.youControl = true;
    board.battlefield.append(unknownRoom);
    EXPECT_EQ(count.evaluate(board), std::nullopt);
}

TEST(T8_312ContinuousStaticKeysPart2, RampagingSoulragersDoorGateIsRead)
{
    // "gets +3/+0 as long as there are two or more unlocked doors among Rooms you control".
    const QStringList veto =
        vetoOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | AddPower$ 3 | CheckSVar$ X | SVarCompare$ "
                              "GE2\nSVar:X:Count$UnlockedDoors"));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}
