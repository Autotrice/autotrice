// W16-TOKEN-AMOUNT-EXPR: player-property counts used by `TokenAmount$` (and any other computed amount).
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/token_effect.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::PlayerStats;

namespace
{
PlayerStats player(bool you, int life, int hand, int poison)
{
    PlayerStats stats;
    stats.you = you;
    stats.life = life;
    stats.hand = hand;
    stats.counters.insert(QStringLiteral("poison"), poison);
    return stats;
}

BoardView threePlayers()
{
    BoardView board;
    board.yourLife = 20;
    board.playerStats = {player(true, 20, 7, 5), player(false, 12, 4, 3), player(false, 30, 1, 2)};
    return board;
}

std::optional<int> eval(const char *text, const BoardView &board, const QMap<QString, QString> &svars = {})
{
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    EXPECT_TRUE(expr.isSupported()) << text;
    return expr.evaluate(board);
}
} // namespace

TEST(TokenAmountCounts, OpponentPlayerProperties)
{
    const BoardView board = threePlayers();
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyIsCorrupted", board), 1);
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyHasCardsInHand_Card_GE4", board), 1);
    EXPECT_EQ(eval("PlayerCount$HasPropertyHasCardsInHand_Card_LE1", board), 1);
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertylifeLTCount$YourLifeTotal", board), 1);
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyHasCardsInHand_Card_GTY", board, {{"Y", "Number$0"}}), 2);
    EXPECT_EQ(eval("Count$TotalOppPoisonCounters", board), 5);
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertyIsCorrupted", BoardView()), std::nullopt);
}

TEST(TokenAmountCounts, OpponentsControllingAPermanent)
{
    BoardView board;
    CardFacts artifact;
    artifact.typesKnown = true;
    artifact.types = {"Artifact"};
    board.battlefield = {artifact, artifact};
    board.battlefieldControllers = {2, 2};
    board.allOpponentIds = {2, 3};
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertycontrolsArtifact/Plus.1", board), 2);
}

TEST(TokenAmountCounts, TokenAcceptsTheAmount)
{
    const QMap<QString, QString> svars = {{"X", "PlayerCountOpponents$HasPropertyIsCorrupted"}};
    const auto token = rules::TokenEffect::parse(
        rules::ScriptAbility::parse("DB$ Token | TokenScript$ g_1_1_wurm | TokenAmount$ X"), &svars);
    EXPECT_TRUE(token.unsupported.isEmpty());
    EXPECT_TRUE(
        CountExpr::parseAmount("PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered", {}).isSupported());
}

TEST(TokenAmountCounts, OpponentsControllingARememberedPermanent)
{
    BoardView board;
    CardFacts artifact;
    artifact.typesKnown = true;
    artifact.types = {"Artifact"};
    board.battlefield = {artifact, artifact, artifact};
    board.battlefieldControllers = {2, 2, 3};
    board.allOpponentIds = {2, 3};
    // Without remembered facts the selector answers Unknown, never zero.
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered", board), std::nullopt);
    board.battlefield[0].rememberedKnown = true;
    board.battlefield[0].isRemembered = true;
    board.battlefield[1].rememberedKnown = true;
    board.battlefield[2].rememberedKnown = true;
    // Only the first opponent controls a remembered permanent.
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered", board), 1);
    board.battlefield[0].isRemembered = false;
    EXPECT_EQ(eval("PlayerCountOpponents$HasPropertycontrolsPermanent.IsRemembered", board), 0);
}

TEST(TokenAmountCounts, CommanderCastsFromTheCommandZone)
{
    BoardView board;
    EXPECT_EQ(eval("Count$TotalCommanderCastFromCommandZone", board), std::nullopt);
    board.commanderCasts = 3;
    EXPECT_EQ(eval("Count$TotalCommanderCastFromCommandZone", board), 3);
    EXPECT_EQ(eval("Count$TotalCommanderCastFromCommandZone/Twice", board), 6);
}

TEST(TokenAmountCounts, CastFromGraveyard)
{
    BoardView board;
    EXPECT_EQ(eval("Count$wasCastFromGraveyard.10.5", board), std::nullopt);
    board.castFromGraveyard = true;
    EXPECT_EQ(eval("Count$wasCastFromGraveyard.10.5", board), 10);
    board.castFromGraveyard = false;
    EXPECT_EQ(eval("Count$wasCastFromGraveyard.10.5", board), 5);
}

TEST(TokenAmountCounts, CastFromGraveyardResultMayBeAnSVar)
{
    const auto expr = CountExpr::parseAmount("Y", {{"Y", "Count$wasCastFromGraveyard.X.2"}, {"X", "Number$7"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.castFromGraveyard = true;
    EXPECT_EQ(expr.evaluate(board), 7);
}
