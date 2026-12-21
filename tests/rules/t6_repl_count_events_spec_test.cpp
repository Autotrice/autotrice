// T6-REPL-COUNT-EVENTS: the amount-modifier leftovers a second pass of t5b-repl-count-events reads
// (rules/replacement_spec.cpp). Scripts are made-up cards except where a real line is quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(T6ReplCountEvents, MillAmountReadsAnOpponentsMill)
{
    // Bruvac the Grandiloquent: "If an opponent would mill one or more cards, they mill twice that many cards instead."
    const ReplacementSpec twice = parseLine(
        "Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | ReplaceWith$ MillTwice | Description$ x",
        {{"MillTwice", "DB$ ReplaceEffect | VarName$ Number | VarValue$ X"},
         {"X", "ReplaceCount$Number/Twice"}});
    EXPECT_EQ(twice.kind, ReplacementSpec::MillAmountLine);
    EXPECT_TRUE(twice.events & ReplacementSpec::MillEvent);
    EXPECT_TRUE(twice.millAmount.opponent);
    EXPECT_FALSE(twice.millAmount.you);
    EXPECT_EQ(twice.millAmount.multiplier, 2);
    EXPECT_EQ(twice.millAmount.add, 0);

    // The Water Crystal: "If an opponent would mill one or more cards, they mill that many cards plus four instead."
    const ReplacementSpec plus = parseLine(
        "Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | ReplaceWith$ MillPlus4 | Description$ x",
        {{"MillPlus4", "DB$ ReplaceEffect | VarName$ Number | VarValue$ X"},
         {"X", "ReplaceCount$Number/Plus.4"}});
    EXPECT_EQ(plus.kind, ReplacementSpec::MillAmountLine);
    EXPECT_EQ(plus.millAmount.multiplier, 1);
    EXPECT_EQ(plus.millAmount.add, 4);

    // A `You` line is the holder's own mill, and no player filter is every mill.
    const ReplacementSpec you =
        parseLine("Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ MillTwice",
                  {{"MillTwice", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Twice"}});
    EXPECT_EQ(you.kind, ReplacementSpec::MillAmountLine);
    EXPECT_TRUE(you.millAmount.you);
    EXPECT_FALSE(you.millAmount.opponent);
    const ReplacementSpec any =
        parseLine("Event$ Mill | ActiveZones$ Battlefield | ReplaceWith$ MillTwice",
                  {{"MillTwice", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Twice"}});
    EXPECT_EQ(any.kind, ReplacementSpec::MillAmountLine);
    EXPECT_FALSE(any.millAmount.you);
    EXPECT_FALSE(any.millAmount.opponent);
}

TEST(T6ReplCountEvents, GainLifeLosesInstead)
{
    // Plague Drone: "If an opponent would gain life, that player loses that much life instead."
    const ReplacementSpec s =
        parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RLoseLife | "
                  "AILogic$ LoseLife | Description$ x",
                  {{"RLoseLife", "DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer"},
                   {"X", "ReplaceCount$LifeGained"}});
    EXPECT_EQ(s.kind, ReplacementSpec::LifeGainAmountLine);
    EXPECT_TRUE(s.lifeGain.loseInstead);
    EXPECT_TRUE(s.lifeGain.opponent);
    EXPECT_FALSE(s.lifeGain.you);
    EXPECT_FALSE(s.lifeGain.prevent);

    // A body that loses a different amount is not read.
    EXPECT_EQ(parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RLoseLife",
                        {{"RLoseLife", "DB$ LoseLife | LifeAmount$ 1 | Defined$ ReplacedPlayer"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // Nor one that loses someone else's life.
    EXPECT_EQ(parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RLoseLife",
                        {{"RLoseLife", "DB$ LoseLife | LifeAmount$ X | Defined$ You"},
                         {"X", "ReplaceCount$LifeGained"}})
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T6ReplCountEvents, MillAmountRefusesWhatTheServerCannotApply)
{
    // Another player filter is not read.
    EXPECT_EQ(parseLine("Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ Opponent.IsRemembered | "
                        "ReplaceWith$ MillTwice",
                        {{"MillTwice", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Twice"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // A body that changes something else is not the amount shape.
    EXPECT_EQ(parseLine("Event$ Mill | ActiveZones$ Battlefield | ReplaceWith$ Odd",
                        {{"Odd", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Number/Twice"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // An amount the parser cannot read leaves the line manual.
    EXPECT_EQ(parseLine("Event$ Mill | ActiveZones$ Battlefield | ReplaceWith$ Odd",
                        {{"Odd", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/HalfDown"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // Not a battlefield permanent line.
    EXPECT_EQ(parseLine("Event$ Mill | ActiveZones$ Command | ReplaceWith$ MillTwice",
                        {{"MillTwice", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Twice"}})
                  .kind,
              ReplacementSpec::Unsupported);
}
