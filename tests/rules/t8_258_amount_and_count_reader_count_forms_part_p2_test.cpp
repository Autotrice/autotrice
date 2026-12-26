// t8-258 amount and count reader, count forms (part 2): Count$AbilityYouCtrl, Count$BloodthirstAmount,
// Count$CardBasePower and ChosenCard$TotalValue <Keyword>.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{

CardFacts creatureWith(const QStringList &keywords, bool youControl = true)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {"Creature"};
    card.youControl = youControl;
    card.keywordsKnown = true;
    card.keywords = keywords;
    return card;
}

} // namespace

TEST(T8P2CountForms, AbilityYouCtrlCountsEachListedKeywordOnce)
{
    const CountExpr expr = CountExpr::parseAmount("Count$AbilityYouCtrl Flying,First Strike,Haste,Reach", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.battlefield = {creatureWith({"Flying", "Haste"}), creatureWith({"Flying", "Menace"}),
                         creatureWith({"first strike"}), creatureWith({"Reach"}, false)};
    EXPECT_EQ(expr.evaluate(board), 3); // Flying, Haste, First Strike; the opponent's Reach is not yours
}

TEST(T8P2CountForms, AbilityYouCtrlStaysManualWhenAKeywordListIsUnknown)
{
    const CountExpr expr = CountExpr::parseAmount("Count$AbilityYouCtrl Flying,Haste", {});
    BoardView board;
    CardFacts unknown = creatureWith({});
    unknown.keywordsKnown = false;
    board.battlefield = {creatureWith({"Flying"}), unknown};
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.battlefield = {creatureWith({"Flying", "Haste"}), unknown};
    EXPECT_EQ(expr.evaluate(board), 2); // nothing left to find
}

TEST(T8P2CountForms, AbilityYouCtrlStaysManualWhenATypeChangingStaticIsActive)
{
    const CountExpr expr = CountExpr::parseAmount("Count$AbilityYouCtrl Flying,Haste", {});
    BoardView board;
    CardFacts mutableTypes = creatureWith({"Flying"});
    mutableTypes.typesMutable = true;
    board.battlefield = {mutableTypes};
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST(T8P2CountForms, AbilityYouCtrlIgnoresNonCreatureWithUnknownKeywords)
{
    const CountExpr expr = CountExpr::parseAmount("Count$AbilityYouCtrl Flying,Haste", {});
    BoardView board;
    CardFacts land;
    land.typesKnown = true;
    land.types = {"Land"};
    land.youControl = true;
    land.keywordsKnown = false;
    board.battlefield = {creatureWith({"Flying"}), land};
    EXPECT_EQ(expr.evaluate(board), 1);
}

TEST(T8P2CountForms, BloodthirstAmountIsTheDamageDealtToOpponents)
{
    const CountExpr expr = CountExpr::parseAmount("Count$BloodthirstAmount", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no history: manual
    auto history = std::make_shared<TurnHistory>();
    history->damageTaken[2] = 3;
    history->damageTaken[3] = 4;
    history->damageTaken[1] = 5; // yours
    board.turnHistory = history;
    board.viewerId = 1;
    board.opponentIds = {2, 3};
    EXPECT_EQ(expr.evaluate(board), 7);
}

TEST(T8P2CountForms, CardBasePowerReadsThePrintedPower)
{
    const CountExpr expr = CountExpr::parseAmount("Count$CardBasePower", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    CardFacts card;
    card.powerKnown = true;
    card.power = 9; // pumped
    board.sourceCard = card;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // base not known
    board.sourceCard->basePowerKnown = true;
    board.sourceCard->basePower = 2;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8P2CountForms, ChosenCardTotalValueSumsTheKeywordValues)
{
    const CountExpr expr = CountExpr::parseAmount("ChosenCard$TotalValue Toxic", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.chosenCards = QList<CardFacts>{creatureWith({"Toxic:2", "Flying", "Toxic:1"})};
    EXPECT_EQ(expr.evaluate(board), 3);
    board.chosenCards = QList<CardFacts>{creatureWith({"Flying"})};
    EXPECT_EQ(expr.evaluate(board), 0);
}

TEST(T8P2CountForms, TheFourCardsLeaveTheRefusals)
{
    const QString svars = "SVar:X:Count$AbilityYouCtrl Flying,Haste\n"
                          "SVar:Y:Count$BloodthirstAmount\n"
                          "SVar:Z:Count$CardBasePower\n"
                          "SVar:W:ChosenCard$TotalValue Toxic\n";
    for (const char *name : {"X", "Y", "Z", "W"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ ") +
                             QLatin1String(name) + QLatin1Char('\n') + svars;
        const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_FALSE(support.abilities.isEmpty());
        for (const QString &reason : support.abilities[0].reasons) {
            EXPECT_FALSE(reason.startsWith(QLatin1String("count:"))) << name << ": " << reason.toStdString();
        }
    }
}
