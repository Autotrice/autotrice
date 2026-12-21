// T6-TRIG-GATES-NONPHASE: the second pass over the shared intervening-if gate (CR 603.4) on every trigger mode:
// the Phase player conditions (a player has the most life / the most cards in hand), the inverse Revolt$ None,
// LifeLost's LifeAmount$ and the Present* forms left manual by the first pass. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

PlayerStats player(bool you, int life, int hand)
{
    PlayerStats stats;
    stats.you = you;
    stats.life = life;
    stats.hand = hand;
    return stats;
}

} // namespace

TEST(TrigGatesNonPhase6, PhaseMostLifeCondition)
{
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
                                                   "APlayerHasMoreLifeThanEachOther$ True | Execute$ X"));
    EXPECT_EQ(spec.gate.named, QStringLiteral("MostLife"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("APlayerHasMoreLifeThanEachOther")));
    EXPECT_TRUE(spec.phaseReady) << spec.unsupported.join(",").toStdString();

    BoardView board;
    board.playerStats = {player(true, 10, 3), player(false, 8, 4)};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    // A tie for the highest life means no player has more life than each other player.
    board.playerStats = {player(true, 10, 3), player(false, 10, 4)};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);
    // One unknown life total makes the comparison unknown.
    PlayerStats hidden;
    hidden.hand = 2;
    board.playerStats = {player(true, 10, 3), hidden};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Unknown);
}

TEST(TrigGatesNonPhase6, PhaseMostCardsInHandCondition)
{
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
                                                   "APlayerHasMostCardsInHand$ True | Execute$ X"));
    EXPECT_EQ(spec.gate.named, QStringLiteral("MostCardsInHand"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("APlayerHasMostCardsInHand")));
    EXPECT_TRUE(spec.phaseReady) << spec.unsupported.join(",").toStdString();

    BoardView board;
    board.playerStats = {player(true, 10, 5), player(false, 8, 2), player(false, 6, 1)};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    board.playerStats = {player(true, 10, 5), player(false, 8, 5)};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);

    // A written value other than True is not the condition.
    const TriggerSpec other = specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | APlayerHasMostCardsInHand$ False | "
                                                    "Execute$ X"));
    EXPECT_TRUE(hasModeReason(other, QStringLiteral("APlayerHasMostCardsInHand")));
}

TEST(TrigGatesNonPhase6, PhaseRevoltNoneIsTheInverse)
{
    const TriggerSpec none = specOf(
        QStringLiteral("Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | Revolt$ None | Execute$ X"));
    EXPECT_TRUE(none.revoltNone);
    EXPECT_FALSE(none.revolt);
    EXPECT_FALSE(hasModeReason(none, QStringLiteral("Revolt")));
    EXPECT_TRUE(none.phaseReady) << none.unsupported.join(",").toStdString();

    const TriggerSpec holds =
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Revolt$ True | Execute$ X"));
    EXPECT_TRUE(holds.revolt);
    EXPECT_FALSE(holds.revoltNone);
    EXPECT_FALSE(hasModeReason(holds, QStringLiteral("Revolt")));

    const TriggerSpec other =
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Revolt$ False | Execute$ X"));
    EXPECT_TRUE(hasModeReason(other, QStringLiteral("Revolt")));
}

TEST(TrigGatesNonPhase6, PresentDefinedRememberedCountsRememberedCards)
{
    // Planetarium of Wan Shi Tong: `PresentDefined$ Remembered | IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0`.
    const TriggerSpec spec = specOf(QStringLiteral(
        "Mode$ Scry | ValidPlayer$ You | PresentDefined$ Remembered | IsPresent$ Card.ThisTurnCast | "
        "PresentCompare$ EQ0 | Execute$ X"));
    EXPECT_EQ(spec.gate.presentDefined, QStringLiteral("Remembered"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("IsPresent")));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentCompare")));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentDefined")));

    BoardView board;
    CardFacts card;
    card.castThisTurnKnown = true;
    card.castThisTurn = false;
    board.remembered = QList<CardFacts>{card};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    card.castThisTurn = true;
    board.remembered = QList<CardFacts>{card};
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);
    // The caller doesn't know the remembered set: unknown, never a wrong yes.
    board.remembered.reset();
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Unknown);
}

TEST(TrigGatesNonPhase6, LifeLostAmountIsTheEventsAmount)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ LifeLost | ValidPlayer$ You | LifeAmount$ EQ1 | Execute$ X"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeAmount")));

    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LifeLost);
    ASSERT_TRUE(rule != nullptr);
    ASSERT_TRUE(rule->matches != nullptr);
    TriggerContext context;
    context.subjectIsController = true;
    context.lifeAmount = 1;
    EXPECT_TRUE(rule->matches(spec, context));
    context.lifeAmount = 2;
    EXPECT_FALSE(rule->matches(spec, context));
    // An unreadable amount never matches: a wrong offer is worse than none.
    context.lifeAmount = -1;
    EXPECT_FALSE(rule->matches(spec, context));
}
