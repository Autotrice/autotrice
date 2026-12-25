/** @file t8_004_amount_and_count_reader_count_forms_part_test.cpp
 *  @brief T8-004 (part 1): the amount and count reader's `PlayerCount<set>$` extremes share one table.
 *         `HighestValid` / `LowestValid` read any player set, the players themselves included, and the
 *         `ValidHand Card.YouOwn` spelling reads the hand sizes the reader already knows.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::PlayerStats;

namespace
{

PlayerStats player(int id, bool you, int hand = 0)
{
    PlayerStats stats;
    stats.id = id;
    stats.you = you;
    stats.life = 20;
    stats.hand = hand;
    return stats;
}

CardFacts permanent(const QString &type)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {type};
    return card;
}

/// You (id 0), two opponents (ids 1 and 2). Your hand is 4, theirs 1 and 6.
BoardView board()
{
    BoardView view;
    view.viewerId = 0;
    view.playerStats = {player(0, true, 4), player(1, false, 1), player(2, false, 6)};
    view.allOpponentIds = {1, 2};
    // Lands: you 2, opponent 1 one, opponent 2 three. Creatures: you 1, opponent 1 two, opponent 2 none.
    view.battlefield = {permanent(QStringLiteral("Land")),     permanent(QStringLiteral("Land")),
                        permanent(QStringLiteral("Land")),     permanent(QStringLiteral("Land")),
                        permanent(QStringLiteral("Land")),     permanent(QStringLiteral("Land")),
                        permanent(QStringLiteral("Creature")), permanent(QStringLiteral("Creature")),
                        permanent(QStringLiteral("Creature"))};
    view.battlefieldControllers = {0, 0, 1, 2, 2, 2, 0, 1, 1};
    return view;
}

std::optional<int> eval(const char *text, const BoardView &view)
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
    EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
    return expr.evaluate(view);
}

} // namespace

// The shared family table reads Highest/LowestValid for the Players set, not only for opponents (Scholarship
// Sponsor's `PlayerCountPlayers$HighestValid Land.YouCtrl`; Hooded Horror's `HighestValid Creature.YouCtrl`).
TEST(T8_004AmountAndCountReaderCountFormsPart, HighestValidReadsEveryPlayer)
{
    const BoardView view = board();
    EXPECT_EQ(eval("PlayerCountPlayers$HighestValid Land.YouCtrl", view), 3);
    EXPECT_EQ(eval("PlayerCountPlayers$LowestValid Land.YouCtrl", view), 1);
    EXPECT_EQ(eval("PlayerCountPlayers$HighestValid Creature.YouCtrl", view), 2);
    EXPECT_EQ(eval("PlayerCountPlayers$LowestValid Creature.YouCtrl", view), 0);
    // The opponents-only set keeps its own reading.
    EXPECT_EQ(eval("PlayerCountOpponents$HighestValid Land.YouCtrl", view), 3);
    EXPECT_EQ(eval("PlayerCountOpponents$LowestValid Creature.YouCtrl", view), 0);
    // A named player set works the same way.
    BoardView one = board();
    one.rememberedPlayerIds = QList<int>{1};
    EXPECT_EQ(eval("PlayerCountRemembered$HighestValid Creature.YouCtrl", one), 2);
}

// The `ValidHand Card.YouOwn` extreme is the extreme hand size, the same number the stat spelling gives.
TEST(T8_004AmountAndCountReaderCountFormsPart, HandExtremesReadEveryHandSize)
{
    const BoardView view = board();
    EXPECT_EQ(eval("PlayerCountPlayers$LowestValidHand Card.YouOwn", view), 1);
    EXPECT_EQ(eval("PlayerCountPlayers$HighestValidHand Card.YouOwn", view), 6);
    EXPECT_EQ(eval("PlayerCountPlayers$LowestCardsInHand", view), 1);
    EXPECT_EQ(eval("PlayerCountPlayers$HighestCardsInHand", view), 6);
    EXPECT_EQ(eval("PlayerCountOpponents$HighestValidHand Card.YouOwn", view), 6);
}

// The two forms that read the remembered (discarded) set or the biggest graveyard keep their own nodes.
TEST(T8_004AmountAndCountReaderCountFormsPart, RememberedExtremesKeepTheirNodes)
{
    const CountExpr discarded =
        CountExpr::parseAmount("PlayerCountPlayers$HighestValidGraveyard,Library,Exile Card.IsRemembered+YouOwn", {});
    EXPECT_TRUE(discarded.isSupported()) << discarded.unsupported.join(',').toStdString();
    BoardView view;
    view.playerStats = {player(0, true)};
    view.highestDiscarded = 3;
    EXPECT_EQ(discarded.evaluate(view), 3);

    const CountExpr graveyard = CountExpr::parseAmount("PlayerCountPlayers$HighestValidGraveyard Card.YouOwn", {});
    EXPECT_TRUE(graveyard.isSupported()) << graveyard.unsupported.join(',').toStdString();
    view.highestGraveyard = 5;
    EXPECT_EQ(graveyard.evaluate(view), 5);
}

// The command zone is one of the zone words the count reader takes, alone and next to the battlefield.
TEST(T8_004AmountAndCountReaderCountFormsPart, CommandZoneCounts)
{
    BoardView view = board();
    CardFacts commander = permanent(QStringLiteral("Creature"));
    commander.youOwn = true;
    commander.ownerKnown = true;
    commander.cmcKnown = true;
    commander.cmc = 5;
    view.commandZone = {commander};
    view.commandKnown = true;
    EXPECT_EQ(eval("Count$ValidCommand Creature", view), 1);
    EXPECT_EQ(eval("Count$ValidCommand Card.YouOwn", view), 1);
    EXPECT_EQ(eval("Count$ValidCommand Dragon", view), 0);
    // A board that did not list the command zones keeps the count unknown instead of answering 0.
    BoardView unlisted = board();
    unlisted.commandZone = {commander};
    EXPECT_EQ(eval("Count$ValidCommand Creature", unlisted), std::nullopt);
    // Battlefield and command zone together, the greatest mana value over both: you have a 2 and a 7, the
    // command zone a 5.
    view.battlefield = {permanent(QStringLiteral("Creature")), permanent(QStringLiteral("Creature"))};
    view.battlefield[0].youControl = true;
    view.battlefield[0].cmcKnown = true;
    view.battlefield[0].cmc = 2;
    view.battlefield[1].cmcKnown = true;
    view.battlefield[1].cmc = 7;
    EXPECT_EQ(eval("Count$ValidBattlefield,Command Creature$GreatestCardManaCost", view), 7);
    // A zone the board does not carry stays manual: only the controller's own sideboard is listed (t8-748).
    const CountExpr sideboard = CountExpr::parseAmount("Count$ValidSideboard Card.OppOwn", {});
    EXPECT_FALSE(sideboard.isSupported());
}

// A mixed zone list is read by the `$Greatest` gate too: the greatest mana value over battlefield and graveyard.
TEST(T8_004AmountAndCountReaderCountFormsPart, GreatestReadsMixedZones)
{
    BoardView view = board();
    view.battlefield = {permanent(QStringLiteral("Creature"))};
    view.battlefield[0].cmcKnown = true;
    view.battlefield[0].cmc = 2;
    CardFacts buried = permanent(QStringLiteral("Creature"));
    buried.cmcKnown = true;
    buried.cmc = 6;
    view.yourGraveyard = {buried};
    EXPECT_EQ(eval("Count$ValidBattlefield,Graveyard Creature$GreatestCardManaCost", view), 6);
}

// A selector the reader cannot judge still leaves the form manual.
TEST(T8_004AmountAndCountReaderCountFormsPart, UnreadableSelectorStaysManual)
{
    const CountExpr expr = CountExpr::parseAmount("PlayerCountPlayers$HighestValid Card.Frobnicated", {});
    EXPECT_FALSE(expr.isSupported());
    EXPECT_FALSE(expr.unsupported.isEmpty());
}
