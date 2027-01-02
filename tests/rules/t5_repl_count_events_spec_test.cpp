// T5b-REPL-COUNT-EVENTS: amount-modifier replacement lines the parsers now read (CreateToken with
// ValidPlayer$ Opponent, GainLife prevent and life-total gate, LifeReduced IsPresent gate, RollDice advantage).
// Scripts are made-up cards except where a real line is quoted.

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

TEST(T5ReplCountEvents, TokenAmountReadsOpponentOnlyLines)
{
    // Bloodspatter Vampire: "If an opponent would create a Clue token, they create a Blood token instead."
    const ReplacementSpec s =
        parseLine("Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ValidToken$ Clue | "
                  "ReplaceWith$ TokenReplace | Description$ x",
                  {{"TokenReplace", "DB$ ReplaceToken | Type$ ReplaceToken | TokenScript$ c_a_blood_draw"}});
    EXPECT_EQ(s.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_TRUE(s.tokenAmount().playerOpponent);
    EXPECT_FALSE(s.tokenAmount().playerYou);

    // The same body with ValidPlayer$ You stays the holder's own creation.
    const ReplacementSpec you =
        parseLine("Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ You | ValidToken$ Clue | ReplaceWith$ "
                  "TokenReplace",
                  {{"TokenReplace", "DB$ ReplaceToken | Type$ ReplaceToken | TokenScript$ c_a_blood_draw"}});
    EXPECT_EQ(you.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_TRUE(you.tokenAmount().playerYou);
    EXPECT_FALSE(you.tokenAmount().playerOpponent);

    // Another player filter is not read.
    EXPECT_EQ(parseLine("Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ Player | ValidToken$ Clue | "
                        "ReplaceWith$ TokenReplace",
                        {{"TokenReplace", "DB$ ReplaceToken | Type$ ReplaceToken | TokenScript$ c_a_blood_draw"}})
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, GainLifePreventLine)
{
    // Sulfuric Vortex: "If a player would gain life, that player gains no life instead."
    const ReplacementSpec s =
        parseLine("Event$ GainLife | ActiveZones$ Battlefield | Prevent$ True | AILogic$ NoLife | Description$ x");
    EXPECT_EQ(s.kind, ReplacementSpec::LifeGainAmountLine);
    EXPECT_TRUE(s.lifeGain().prevent);
    EXPECT_FALSE(s.lifeGain().you);
    EXPECT_FALSE(s.lifeGain().opponent);
    EXPECT_FALSE(s.lifeGain().condition.conditional);

    // A prevent line with a body is not this shape.
    EXPECT_EQ(
        parseLine("Event$ GainLife | ActiveZones$ Battlefield | Prevent$ True | ReplaceWith$ GainDouble",
                  {{"GainDouble", "DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ ReplaceCount$LifeGained/Twice"}})
            .kind,
        ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, GainLifeReadsALifeTotalGate)
{
    // Phial of Galadriel: "If you would gain life while you have 5 or less life, you gain twice that much life
    // instead."
    const ReplacementSpec s =
        parseLine("Event$ GainLife | ActiveZones$ Battlefield | CheckSVar$ Y | SVarCompare$ LE5 | ValidPlayer$ You | "
                  "ReplaceWith$ GainDouble | AILogic$ DoubleLife | Description$ x",
                  {{"GainDouble", "DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ X"},
                   {"X", "ReplaceCount$LifeGained/Twice"},
                   {"Y", "Count$YourLifeTotal"}});
    EXPECT_EQ(s.kind, ReplacementSpec::LifeGainAmountLine);
    EXPECT_EQ(s.lifeGain().multiplier, 2);
    EXPECT_TRUE(s.lifeGain().you);
    EXPECT_TRUE(s.lifeGain().condition.conditional);
    EXPECT_TRUE(s.lifeGain().condition.hasSVarCheck);
    EXPECT_EQ(s.lifeGain().condition.svarCompare.op, ConditionCompare::LE);
    EXPECT_EQ(s.lifeGain().condition.svarCompare.value, 5);

    // An unreadable compare leaves the line manual.
    EXPECT_EQ(
        parseLine("Event$ GainLife | ActiveZones$ Battlefield | CheckSVar$ Y | SVarCompare$ Z | "
                  "ValidPlayer$ You | ReplaceWith$ GainDouble",
                  {{"GainDouble", "DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ ReplaceCount$LifeGained/Twice"},
                   {"Y", "Count$YourLifeTotal"},
                   {"Z", "Count$YourLifeTotal"}})
            .kind,
        ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, LifeReducedReadsAnIsPresentGate)
{
    // Worship: "If you control a creature, damage that would reduce your life total to less than 1 reduces it to 1
    // instead."
    const ReplacementSpec s = parseLine(
        "Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | IsDamage$ True | "
        "IsPresent$ Creature.YouCtrl | ReplaceWith$ ReduceLoss | Description$ x",
        {{"ReduceLoss", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ X"},
         {"X", "ReplaceCount$Amount/LimitMax.Difference"},
         {"Difference", "Count$YourLifeTotal/Minus.1"}});
    EXPECT_EQ(s.kind, ReplacementSpec::LifeReducedLine);
    EXPECT_EQ(s.lifeReduced().floor, 1);
    EXPECT_TRUE(s.lifeReduced().damageOnly);
    EXPECT_TRUE(s.lifeReduced().condition.conditional);
    EXPECT_TRUE(s.lifeReduced().condition.hasPresence);
    EXPECT_TRUE(s.lifeReduced().condition.presentSelector.isSupported());

    // A selector the board can't read leaves the line manual.
    EXPECT_EQ(parseLine("Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | "
                        "IsDamage$ True | IsPresent$ Card.nonPurple | ReplaceWith$ ReduceLoss",
                        {{"ReduceLoss", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ X"},
                         {"X", "ReplaceCount$Amount/LimitMax.Difference"},
                         {"Difference", "Count$YourLifeTotal/Minus.1"}})
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, LifeReducedDoublesAnOpponentsLoss)
{
    // Bloodletter of Aclazotz: "If an opponent would lose life during your turn, they lose twice that much life
    // instead."
    const ReplacementSpec s =
        parseLine("Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | ReplaceWith$ LoseTwice | "
                  "ActiveZones$ Battlefield | Description$ x",
                  {{"LoseTwice", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice"}});
    EXPECT_EQ(s.kind, ReplacementSpec::LifeReducedLine);
    EXPECT_TRUE(s.lifeReduced().doubles);
    EXPECT_TRUE(s.lifeReduced().opponent);
    EXPECT_TRUE(s.lifeReduced().yourTurn);
    EXPECT_FALSE(s.lifeReduced().damageOnly);

    // Without PlayerTurn$ True the doubling is not read.
    EXPECT_EQ(
        parseLine("Event$ LifeReduced | ValidPlayer$ Opponent | ReplaceWith$ LoseTwice | ActiveZones$ Battlefield",
                  {{"LoseTwice", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice"}})
            .kind,
        ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, LifeReducedMonarchPrevention)
{
    // Archon of Coronation: "as long as you're the monarch, damage doesn't cause you to lose life."
    const ReplacementSpec s = parseLine("Event$ LifeReduced | ValidPlayer$ You | IsDamage$ True | Monarch$ True | "
                                        "Layer$ CantHappen | ActiveZones$ Battlefield | Description$ x");
    EXPECT_EQ(s.kind, ReplacementSpec::LifeReducedLine);
    EXPECT_TRUE(s.lifeReduced().monarchOnly);
    EXPECT_TRUE(s.lifeReduced().preventAll);
    EXPECT_TRUE(s.lifeReduced().damageOnly);

    // The same line with a body is not this shape.
    EXPECT_EQ(parseLine("Event$ LifeReduced | ValidPlayer$ You | IsDamage$ True | Monarch$ True | Layer$ CantHappen | "
                        "ReplaceWith$ ReduceLoss",
                        {{"ReduceLoss", "DB$ ReplaceEffect | VarName$ Amount | VarValue$ X"},
                         {"X", "ReplaceCount$Amount/LimitMax.Difference"},
                         {"Difference", "Count$YourLifeTotal/Minus.1"}})
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, RollDiceAdvantage)
{
    // Pixie Guide: roll one more die and ignore the lowest.
    const ReplacementSpec s = parseLine(
        "Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ PlusRoll | Description$ x",
        {{"PlusRoll", "DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Plus.1 | "
                      "SubAbility$ IgnoreLowest"},
         {"IgnoreLowest", "DB$ ReplaceEffect | VarName$ Ignore | VarValue$ ReplaceCount$Ignore/Plus.1"}});
    EXPECT_EQ(s.kind, ReplacementSpec::RollDiceAdvantageLine);

    // A line that changes something else is not the advantage shape.
    EXPECT_EQ(
        parseLine("Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ SwapRoll",
                  {{"SwapRoll", "DB$ ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self"}})
            .kind,
        ReplacementSpec::Unsupported);
}

TEST(T5ReplCountEvents, OtherReadsStayManualForNow)
{
    // Effect-hosted amount lines are applied by another slice (effect_static.cpp is owned).
    EXPECT_EQ(parseLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidCause$ Triggered.Modular | "
                        "ValidCard$ Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | "
                        "ReplaceWith$ AddOneMoreCounter",
                        {{"AddOneMoreCounter", "DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | "
                                               "Amount$ X"},
                         {"X", "ReplaceCount$CounterNum/Plus.1"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // #2144 reads "instead lose that much life" (Plague Drone, Tainted Remedy) as a life-gain line with loseInstead.
    EXPECT_NE(parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RLoseLife",
                        {{"RLoseLife", "DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer"},
                         {"X", "ReplaceCount$LifeGained"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // Rain of Gore's source filter is read: the server knows the cause of a life change.
    EXPECT_NE(parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Player | "
                        "ValidSource$ SpellAbility | SourceController$ True | ReplaceWith$ RLoseLife",
                        {{"RLoseLife", "DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer"},
                         {"X", "ReplaceCount$LifeGained"}})
                  .kind,
              ReplacementSpec::Unsupported);
    // SourceController$ is only read beside ValidSource$ and only as True.
    EXPECT_EQ(parseLine("Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Player | "
                        "SourceController$ True | ReplaceWith$ RLoseLife",
                        {{"RLoseLife", "DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer"},
                         {"X", "ReplaceCount$LifeGained"}})
                  .kind,
              ReplacementSpec::Unsupported);
}
