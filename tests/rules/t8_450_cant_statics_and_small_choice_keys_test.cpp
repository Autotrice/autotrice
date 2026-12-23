// t8-450: re-bucketed leftovers - cant-statics and small choice keys.
// One gap here is card-backed: a combined `Mode$ CantAttack,CantBlock` line whose `CheckSVar$ X` gate is
// `PlayerCountPlayers$LowestValidHand Card.YouOwn` (the smallest hand size). Every other reason this slice
// grouped (Foretell on cards in hand, LosesGame.ValidPlayer, Cloak / UnlockDoor / Vote choice keys, the
// Commander attribute, emblem mana values, the pay-to-ignore CantBeCast / CantPlayLand statics) needs an
// engine piece that does not fit one slice and stays manual; they are named in the PR.
// Scripts are made-up cards; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
const char *kLowestHandX = "PlayerCountPlayers$LowestValidHand Card.YouOwn";
const char *kHighestHandX = "PlayerCountPlayers$HighestValidHand Card.YouOwn";

QMap<QString, QString> svarsOf(const char *x)
{
    return {{QStringLiteral("X"), QString::fromLatin1(x)}};
}

/// One player per hand size, the first being "you"; ids are 1-based like the server's.
BoardView boardWithHands(const QList<int> &hands)
{
    BoardView board;
    int id = 1;
    for (int hand : hands) {
        PlayerStats player;
        player.you = id == 1;
        player.id = id++;
        player.hand = hand;
        board.playerStats.append(player);
    }
    return board;
}

QStringList staticReasonsOf(const char *staticLine, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact Creature\nPT:5/5\nS:") +
                         QString::fromUtf8(staticLine) + QLatin1Char('\n') + QString::fromUtf8(extra);
    const CardFace face = CardScript::parse(text).faces.value(0);
    QStringList reasons;
    for (const ScriptAbility &line : face.statics) {
        reasons += checkStaticLine(face, line);
    }
    return reasons;
}
} // namespace

// The hand extreme is what a CheckSVar gate measures: the smallest hand of the players in the game.
TEST(T8450CantStatics, LowestHandExtremeIsMeasured)
{
    const StaticCondition condition = StaticCondition::parseParams(
        ScriptAbility::parse("Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ X"));
    ASSERT_TRUE(condition.hasSVarCheck);
    const QMap<QString, QString> svars = svarsOf(kLowestHandX);
    const QStringList missing = condition.unmeasurable(svars);
    EXPECT_TRUE(missing.isEmpty()) << missing.join(", ").toStdString();

    // One empty hand makes the restriction not apply (the default compare is GE1).
    const StaticConditionCounts emptyHand = condition.measure(boardWithHands({3, 0, 5}), svars);
    ASSERT_EQ(emptyHand.svar, std::optional<int>(0));
    EXPECT_EQ(condition.evaluate(emptyHand), Match::No);

    const StaticConditionCounts smallest = condition.measure(boardWithHands({3, 2, 5}), svars);
    ASSERT_EQ(smallest.svar, std::optional<int>(2));
    EXPECT_EQ(condition.evaluate(smallest), Match::Yes);
}

// The same form with Highest names the biggest hand.
TEST(T8450CantStatics, HighestHandExtremeIsMeasured)
{
    const StaticCondition condition = StaticCondition::parseParams(
        ScriptAbility::parse("Mode$ CantAttack | ValidCard$ Card.Self | CheckSVar$ X | SVarCompare$ EQ5"));
    const QMap<QString, QString> svars = svarsOf(kHighestHandX);
    EXPECT_TRUE(condition.unmeasurable(svars).isEmpty()) << condition.unmeasurable(svars).join(", ").toStdString();
    const StaticConditionCounts counts = condition.measure(boardWithHands({3, 0, 5}), svars);
    ASSERT_EQ(counts.svar, std::optional<int>(5));
    EXPECT_EQ(condition.evaluate(counts), Match::Yes);
}

// The whole static line is read: the combined attack/block modes and the hand-extreme gate together.
TEST(T8450CantStatics, CombinedCantAttackCantBlockWithHandExtremeGateIsRead)
{
    const QStringList reasons =
        staticReasonsOf("Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ X | Description$ x",
                        "SVar:X:PlayerCountPlayers$LowestValidHand Card.YouOwn\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Only the owned-cards selector is a hand size the board knows; another hand filter stays manual.
TEST(T8450CantStatics, OtherHandSelectorsStayManual)
{
    const StaticCondition condition =
        StaticCondition::parseParams(ScriptAbility::parse("Mode$ CantAttack | ValidCard$ Card.Self | CheckSVar$ X"));
    EXPECT_FALSE(condition.unmeasurable(svarsOf("PlayerCountPlayers$LowestValidHand Creature.YouOwn")).isEmpty());
    EXPECT_FALSE(condition.unmeasurable(svarsOf("PlayerCountPlayers$LowestValidHand Card.YouCtrl")).isEmpty());
}
