// t8-398 Condition gates (part 2): the shared gate reads two more `Condition$` values: `Bargain` (a cast flag,
// recorded on the stack object) and `Evolve` (the entering creature against the host). Scripts are made-up Forge
// syntax, except the card shapes the coverage dump listed (Rowan's Grim Search, Evolving Adaptive).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
LinkGate gate(const char *text)
{
    return LinkGate::parse(ScriptAbility::parse(text));
}

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(text);
}

FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

CardFacts creature(int power, int toughness)
{
    CardFacts card;
    card.powerKnown = true;
    card.power = power;
    card.toughness = toughness;
    return card;
}
} // namespace

TEST(T8_398ConditionGatesConditionP2, BargainIsACastFlag)
{
    const LinkGate g = gate("DB$ Dig | DigNum$ 4 | Condition$ Bargain");
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    EXPECT_EQ(g.named.named, QStringLiteral("Bargain"));
    // Fixed when the spell was cast: no earlier link of the resolve can change it.
    EXPECT_TRUE(g.reads.facts.isEmpty());
    // The resolver owns the key: the effect is judged without it.
    EXPECT_FALSE(
        LinkGate::without(link("DB$ Dig | DigNum$ 4 | Condition$ Bargain")).has(QStringLiteral("Condition")));
}

TEST(T8_398ConditionGatesConditionP2, BargainReadsTheRecordedAnswer)
{
    const StaticCondition condition =
        StaticCondition::parseParams(link("DB$ GainLife | LifeAmount$ 2 | Condition$ Bargain"));
    ASSERT_EQ(condition.named, QStringLiteral("Bargain"));
    BoardView board;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Unknown); // nothing recorded: unknown
    board.bargained = false;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    board.bargained = true;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
}

TEST(T8_398ConditionGatesConditionP2, BargainedCountReadsTheAnswer)
{
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$Bargained.5.2"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.bargained = false;
    EXPECT_EQ(expr.evaluate(board), 2);
    board.bargained = true;
    EXPECT_EQ(expr.evaluate(board), 5);
}

TEST(T8_398ConditionGatesConditionP2, EvolveComparesTheEnteringCreatureWithTheHost)
{
    const StaticCondition condition = StaticCondition::parseParams(link("Mode$ Continuous | Condition$ Evolve"));
    ASSERT_EQ(condition.named, QStringLiteral("Evolve"));
    BoardView board;
    board.sourcePower = 2;
    board.sourceToughness = 2;
    board.triggeredCard = creature(2, 2);
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    board.triggeredCard = creature(3, 1); // greater power
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
    board.triggeredCard = creature(1, 3); // greater toughness
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
    board.triggeredCard = creature(1, 1);
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    // A missing fact is unknown, never false.
    board.triggeredCard.reset();
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Unknown);
}

TEST(T8_398ConditionGatesConditionP2, EvolveTriggerIsSupported)
{
    // Evolving Adaptive's shape: an enters trigger gated on Evolve.
    const QString text = QStringLiteral(
        "Name:Evolving Test\nManaCost:G\nTypes:Creature Phyrexian Warrior\nPT:0/0\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Other | "
        "Condition$ Evolve | TriggerZones$ Battlefield | Execute$ TrigPutCounter\n"
        "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ OIL\n");
    const FaceSupport s = support(text);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(T8_398ConditionGatesConditionP2, BargainSpellIsSupported)
{
    // Rowan's Grim Search's shape: a Dig link gated on the bargain cast flag.
    const QString text = QStringLiteral(
        "Name:Bargain Test\nManaCost:2 B\nTypes:Instant\nK:Bargain\n"
        "A:SP$ Dig | Condition$ Bargain | DigNum$ 4 | ChangeNum$ 2 | Optional$ True | DestinationZone$ Library | "
        "LibraryPosition$ 0 | DestinationZone2$ Graveyard | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBLoseLife\n"
        "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 2\n");
    const FaceSupport s = support(text);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
