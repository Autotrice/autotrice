// T8-412: `Event$ TurnFaceUp` replacements. A `Layer$ CantHappen` line keeps a matching permanent face down
// (Karlov Watchdog, Unable to Scream), and a `Card.Self` line with a PutCounter body puts counters on it as it is
// turned face up (Bubble Smuggler, Hooded Hydra, Crowd-Control Warden). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nTypes:Creature Bear\n") + line + QLatin1Char('\n') + extra;
    const CardFace face = CardScript::parse(text).faces[0];
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(TurnFaceUpReplacements, CantHappenLineBlocksTheFlip)
{
    const ReplacementSpec s = parseLine(
        "R:Event$ TurnFaceUp | ValidCard$ Permanent.OppCtrl | Layer$ CantHappen | ActiveZones$ Battlefield | "
        "PlayerTurn$ True | Description$ Permanents your opponents control can't be turned face up during your turn.");
    EXPECT_EQ(s.kind, ReplacementSpec::TurnFaceUpPrevention);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.turnFaceUpBlock().condition.conditional);
}

TEST(TurnFaceUpReplacements, EnchantedFaceDownPermanentIsABlockedSubject)
{
    const ReplacementSpec s = parseLine(
        "R:Event$ TurnFaceUp | ValidCard$ Card.EnchantedBy+faceDown | Layer$ CantHappen | ActiveZones$ Battlefield");
    EXPECT_EQ(s.kind, ReplacementSpec::TurnFaceUpPrevention);
    EXPECT_FALSE(s.turnFaceUpBlock().condition.conditional);
}

TEST(TurnFaceUpReplacements, OtherLayersAndZonesStayManual)
{
    EXPECT_EQ(parseLine("R:Event$ TurnFaceUp | ValidCard$ Creature | Layer$ Copy").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("R:Event$ TurnFaceUp | ValidCard$ Creature | Layer$ CantHappen | ActiveZones$ Graveyard").kind,
              ReplacementSpec::Unsupported);
    // A subject the selector can't read stays manual.
    EXPECT_EQ(parseLine("R:Event$ TurnFaceUp | ValidCard$ Remembered | Layer$ CantHappen").kind,
              ReplacementSpec::Unsupported);
}

TEST(TurnFaceUpReplacements, SelfCounterBodyIsRead)
{
    const ReplacementSpec s =
        parseLine("R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ AddCounters | ActiveZones$ Battlefield",
                  "SVar:AddCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 4");
    EXPECT_EQ(s.kind, ReplacementSpec::TurnFaceUpCounterLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.turnFaceUpCounters().counterTypes, QStringList{QStringLiteral("P1P1")});
    EXPECT_EQ(s.turnFaceUpCounters().counterNum, 4);
    EXPECT_TRUE(s.turnFaceUpCounters().counterExpr.isEmpty());
}

TEST(TurnFaceUpReplacements, ComputedCounterAmountIsRead)
{
    const ReplacementSpec s =
        parseLine("R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ AddCounters | ActiveZones$ Battlefield | "
                  "Secondary$ True",
                  "SVar:AddCounters:DB$ PutCounter | Defined$ Self | CounterNum$ X | CounterType$ P1P1\n"
                  "SVar:X:Count$Valid Creature.YouCtrl+Other");
    EXPECT_EQ(s.kind, ReplacementSpec::TurnFaceUpCounterLine);
    EXPECT_EQ(s.turnFaceUpCounters().counterExpr, QStringLiteral("X"));
}

TEST(TurnFaceUpReplacements, OtherBodiesStayManual)
{
    // T8-511: a morph choice is now read as a turn-up question (the server asks and applies it).
    EXPECT_EQ(parseLine("R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ MorphChoice | Layer$ Copy | "
                        "Secondary$ True",
                        "SVar:MorphChoice:DB$ GenericChoice | Defined$ You | Choices$ BigTough,BigPower\n"
                        "SVar:BigPower:DB$ Clone | Defined$ Self | SetPower$ 5 | SetToughness$ 1\n"
                        "SVar:BigTough:DB$ Clone | Defined$ Self | SetPower$ 1 | SetToughness$ 5")
                  .kind,
              ReplacementSpec::TurnFaceUpPromptLine);
    // Counters defined on something other than the permanent itself are not read here.
    EXPECT_EQ(parseLine("R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ AddCounters",
                        "SVar:AddCounters:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 2")
                  .kind,
              ReplacementSpec::Unsupported);
}
