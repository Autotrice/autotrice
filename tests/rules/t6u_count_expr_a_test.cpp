// t6u-count-expr-a: count and amount expressions. Hand sizes of players the server
// names (`ValidHand`), and per-affected-card counts (`AffectedX`) read from the affected card.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{

CardFacts creatureWith(const QStringList &types)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    card.powerKnown = true;
    card.power = 2;
    card.toughness = 2;
    return card;
}

CardFace faceOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Static\nManaCost:2\nTypes:Enchantment\n") + QString::fromUtf8(body);
    return CardScript::parse(text).faces.value(0);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

// The per-affected-card amount reads the affected card, so a count about that card (its
// attacks this turn, its keyword values, its creature types) is supported.
TEST(T6uCountExprA, PerAffectedCountsFromTheAffectedCardAreSupported)
{
    for (const char *body : {"S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX\n"
                             "SVar:AffectedX:Count$CardNumAttacksThisTurn\n",
                             "S:Mode$ Continuous | Affected$ Creature.Samurai+Other+YouCtrl | AddPower$ AffectedX | "
                             "AddToughness$ AffectedX\nSVar:AffectedX:Count$TotalValue Bushido\n",
                             "S:Mode$ Continuous | Affected$ Creature.nonHuman+YouCtrl | AddPower$ AffectedX\n"
                             "SVar:AffectedX:Count$ValidSelf Card$CreatureType/LimitMax.10\n"}) {
        const CardFace face = faceOf(body);
        const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
        EXPECT_EQ(pt.kind, PtStatic::Additive) << body;
        EXPECT_TRUE(pt.power.perAffected) << body;
        EXPECT_TRUE(pt.reasons.isEmpty()) << joined(pt.reasons).toStdString();
    }
}

// Only a `Count$Valid` can say attached to *that* card; other attachment words stay manual.
TEST(T6uCountExprA, PerAffectedAttachedCountStaysManual)
{
    const CardFace face = faceOf("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX\n"
                                 "SVar:AffectedX:Count$Valid Card.AttachedBy\n");
    const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
    EXPECT_FALSE(pt.power.perAffected);
    EXPECT_TRUE(pt.reasons.contains(QStringLiteral("count:AffectedX"))) << joined(pt.reasons).toStdString();
}

TEST(T6uCountExprA, TotalValueSumsTheKeywordOnTheSource)
{
    const CountExpr expr = CountExpr::parseAmount("Count$TotalValue Bushido", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no source: stays manual
    CardFacts card;
    card.keywordsKnown = true;
    card.keywords = {QStringLiteral("Bushido:2")};
    board.sourceCard = card;
    EXPECT_EQ(expr.evaluate(board), 2);
    board.sourceCard->keywords = {QStringLiteral("Bushido:1"), QStringLiteral("Bushido:3"), QStringLiteral("Flying")};
    EXPECT_EQ(expr.evaluate(board), 4);
    board.sourceCard->keywords = {QStringLiteral("Flying")};
    EXPECT_EQ(expr.evaluate(board), 0);
    board.sourceCard->keywords = {QStringLiteral("Bushido:Two")};
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.sourceCard->keywords = {QStringLiteral("Bushido:2")};
    board.sourceCard->keywordsIncomplete = true;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.sourceCard->keywordsIncomplete = false;
    board.sourceCard->keywordsKnown = false;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST(T6uCountExprA, PerAffectedAttackCountReadsTheHistory)
{
    const CountExpr expr = CountExpr::parseAmount("Count$CardNumAttacksThisTurn", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board;
    auto history = std::make_shared<TurnHistory>();
    TurnAttacker attacker;
    attacker.card = {0x1234, 1};
    history->attackers.append(attacker);
    board.turnHistory = history;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no source identity: stays manual
    board.sourceKey = QPair<quintptr, int>(0x1234, 1);
    EXPECT_EQ(expr.evaluate(board), 1);
    history->attackers.append(attacker);
    EXPECT_EQ(expr.evaluate(board), 2);
    board.sourceKey = QPair<quintptr, int>(0x1234, 2); // a different zone-change count is another object
    EXPECT_EQ(expr.evaluate(board), 0);
}

TEST(T6uCountExprA, SelfCreatureTypesRespectLimitMax)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidSelf Card$CreatureType/LimitMax.10", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no source: stays manual
    board.sourceCard = creatureWith(
        {QStringLiteral("Creature"), QStringLiteral("Human"), QStringLiteral("Citizen"), QStringLiteral("Ally")});
    EXPECT_EQ(expr.evaluate(board), 3);
    board.sourceCard = creatureWith({QStringLiteral("Creature"), QStringLiteral("Human"), QStringLiteral("Citizen"),
                                     QStringLiteral("Ally"), QStringLiteral("Soldier"), QStringLiteral("Wizard"),
                                     QStringLiteral("Elf"), QStringLiteral("Cleric"), QStringLiteral("Rogue"),
                                     QStringLiteral("Warrior"), QStringLiteral("Goblin"), QStringLiteral("Merfolk"),
                                     QStringLiteral("Zombie")});
    EXPECT_EQ(expr.evaluate(board), 10);
}

// The targeted player's hand: only its size is public, and the board carries it.
TEST(T6uCountExprA, TargetedPlayerHandSize)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.TargetedPlayerOwn", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    EXPECT_TRUE(expr.usesTarget());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no player target: stays manual
    board.targetPlayerHand = 5;
    EXPECT_EQ(expr.evaluate(board), 5);
}

TEST(T6uCountExprA, DefendingPlayerHandSize)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.DefenderCtrl", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    EXPECT_FALSE(expr.usesTarget());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // outside an attack trigger: stays manual
    board.defendingPlayerHand = 3;
    EXPECT_EQ(expr.evaluate(board), 3);
}

TEST(T6uCountExprA, RememberedPlayersHandSizes)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.OwnedBy Player.IsRemembered", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no remembered players: stays manual
    board.rememberedPlayerIds = QList<int>{2};
    board.playerStats = {PlayerStats{}, PlayerStats{}};
    board.playerStats[0].id = 1;
    board.playerStats[0].hand = 1;
    board.playerStats[1].id = 2;
    board.playerStats[1].hand = 4;
    EXPECT_EQ(expr.evaluate(board), 4);
    board.rememberedPlayerIds = QList<int>{1, 2};
    EXPECT_EQ(expr.evaluate(board), 5);
    board.rememberedPlayerIds = QList<int>{3}; // the server did not name that player's numbers
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

// Hand selectors that could match cards the server never lists stay manual.
TEST(T6uCountExprA, OtherHandSelectorsStayManual)
{
    for (const char *text : {"Count$ValidHand Creature.Legendary+IsRemembered", "Count$ValidHand Card.IsRemembered"}) {
        const CountExpr expr = CountExpr::parseAmount(text, {});
        EXPECT_FALSE(expr.isSupported()) << text;
        EXPECT_TRUE(expr.unsupported.contains(QStringLiteral("count:ValidHand")))
            << text << ": " << joined(expr.unsupported).toStdString();
    }
    // The targeted player's hand is listed only once it was revealed: until then the count has no answer.
    const CountExpr revealed = CountExpr::parseAmount("Count$ValidHand Mountain.TargetedPlayerCtrl", {});
    ASSERT_TRUE(revealed.isSupported()) << joined(revealed.unsupported).toStdString();
    EXPECT_TRUE(revealed.usesTarget());
    EXPECT_TRUE(revealed.usesRevealedHand());
    EXPECT_EQ(revealed.evaluate(BoardView()), std::nullopt);
    EXPECT_TRUE(CountExpr::parseAmount("Count$ValidHand Card.YouOwn", {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount("Count$ValidHand Card.ChosenCtrl", {}).isSupported());
}
