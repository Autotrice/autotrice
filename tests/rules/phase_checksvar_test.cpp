// Count expressions of Phase-trigger intervening-if gates. SVar lines are copied from Forge scripts as test input.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using namespace rules;

namespace
{

CardFacts permanent(const QStringList &types, int power = 0, int cmc = 0, bool yours = false)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    card.powerKnown = true;
    card.power = power;
    card.cmcKnown = true;
    card.cmc = cmc;
    card.youControl = yours;
    return card;
}

/// Players 1 (you), 2 and 3; player 2's phase.
BoardView boardOf(const QList<QPair<int, CardFacts>> &permanents)
{
    BoardView board;
    board.viewerId = 1;
    board.opponentIds = {2, 3};
    board.allOpponentIds = {2, 3};
    board.triggeredPlayerId = 2;
    for (const auto &[controller, facts] : permanents) {
        CardFacts card = facts;
        card.youControl = controller == 1;
        board.battlefield.append(card);
        board.battlefieldControllers.append(controller);
    }
    return board;
}

std::optional<int> count(const QString &expr, const BoardView &board, const QMap<QString, QString> &svars = {})
{
    const CountExpr parsed = CountExpr::parse(expr, svars);
    EXPECT_TRUE(parsed.isSupported()) << expr.toStdString() << " " << parsed.unsupported.join(',').toStdString();
    return parsed.evaluate(board);
}

const QStringList land = {"Land"};
const QStringList creature = {"Creature"};

} // namespace

TEST(PhaseCheckSVar, TriggeredPlayersLandsAgainstEveryOtherPlayer)
{
    const BoardView board = boardOf({{1, permanent(land)},
                                     {2, permanent(land)},
                                     {2, permanent(land)},
                                     {3, permanent(land)},
                                     {3, permanent(land)},
                                     {3, permanent(land)}});
    EXPECT_EQ(count("Count$Valid Land.ControlledBy TriggeredPlayer", board), 2);
    EXPECT_EQ(count("PlayerCountDefinedNonTriggeredPlayer$HighestValid Land.YouCtrl", board), 3);
}

TEST(PhaseCheckSVar, TriggeredPlayersDomain)
{
    const BoardView board = boardOf({{1, permanent({"Land", "Island"})},
                                     {2, permanent({"Land", "Plains", "Swamp"})},
                                     {2, permanent({"Land", "Swamp"})}});
    EXPECT_EQ(count("TriggeredPlayer$DomainPlayer", board), 2);
    EXPECT_TRUE(CountExpr::parse("TriggeredPlayer$DomainPlayer", {}).usesTriggeredPlayer());
}

TEST(PhaseCheckSVar, TriggeredPlayersSpells)
{
    BoardView board = boardOf({});
    auto history = std::make_shared<TurnHistory>();
    for (const int caster : {1, 2, 2}) {
        TurnCast cast;
        cast.casterId = caster;
        cast.spell.card = permanent(creature);
        history->addCast(cast);
    }
    board.turnHistory = history;
    EXPECT_EQ(count("Count$ThisTurnCast_Card.ControlledBy TriggeredPlayer", board), 2);
    EXPECT_EQ(count("Count$ThisTurnCast_Creature.ControlledBy TriggeredPlayer", board), 2);
    EXPECT_TRUE(CountExpr::parse("Count$ThisTurnCast_Card.ControlledBy TriggeredPlayer", {}).usesTriggeredPlayer());
    board.triggeredPlayerId.reset();
    EXPECT_FALSE(count("Count$ThisTurnCast_Card.ControlledBy TriggeredPlayer", board).has_value());
}

TEST(PhaseCheckSVar, GreatestPowerAndManaValue)
{
    BoardView board = boardOf({{1, permanent(creature, 4)},
                               {2, permanent(creature, 4)},
                               {2, permanent(creature, 2)},
                               {1, permanent({"Artifact"}, 0, 5)},
                               {2, permanent({"Artifact"}, 0, 3)}});
    EXPECT_EQ(count("Count$Valid Creature.greatestPower+YouDontCtrl", board), 1);
    EXPECT_EQ(count("Count$Valid Artifact.greatestCMC_Artifact+YouCtrl", board), 1);
    board.battlefield[2].powerKnown = false; // it might be the biggest
    EXPECT_FALSE(count("Count$Valid Creature.greatestPower+YouDontCtrl", board).has_value());
}

TEST(PhaseCheckSVar, LandsPlayed)
{
    BoardView board = boardOf({{1, permanent(land)}, {1, permanent(land)}, {1, permanent(land)}});
    EXPECT_FALSE(count("PlayerCountPropertyYou$LandsPlayed", board).has_value()); // no history kept
    auto history = std::make_shared<TurnHistory>();
    history->landPlays[1] = 1;
    board.turnHistory = history;
    EXPECT_EQ(count("PlayerCountPropertyYou$LandsPlayed", board), 1);
}
