// Fixtures are made-up cards written in Forge syntax; real scripts are only read at runtime (FlowSpecCorpus).

#include "test_helpers.h"

#include <QHash>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/branch_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>

using namespace rules;

namespace
{
using rules_test::parseFace;

// Parses the face's A: line number `index` (0 based) as a flow spec.
FlowSpec specOf(const CardFace &face, int index = 0)
{
    FlowSpec spec;
    EXPECT_TRUE(FlowSpec::parse(face, face.abilities.value(index), spec));
    return spec;
}
} // namespace

TEST(FlowSpecDelayed, PhaseTriggerResolvesExecute)
{
    const CardFace face = parseFace("Name:Test Delay\n"
                                    "ManaCost:2 U\n"
                                    "Types:Sorcery\n"
                                    "A:SP$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigDraw | "
                                    "TriggerDescription$ Draw a card.\n"
                                    "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    const FlowSpec spec = specOf(face);
    EXPECT_EQ(spec.kind, FlowSpec::Kind::DelayedTrigger);
    EXPECT_EQ(spec.triggerMode, "Phase");
    ASSERT_EQ(spec.triggerParams.size(), 1);
    EXPECT_EQ(spec.triggerParams.first().first, "Phase");
    EXPECT_EQ(spec.triggerParams.first().second, "End of Turn");
    EXPECT_TRUE(spec.execute.resolved);
    EXPECT_EQ(spec.execute.ability.api, "Draw");
    EXPECT_TRUE(spec.isSupported());
}

TEST(FlowSpecDelayed, ThisTurnChangesZoneAndRemember)
{
    const CardFace face =
        parseFace("Name:Test Watch\n"
                  "Types:Instant\n"
                  "A:SP$ DelayedTrigger | Cost$ 1 | Mode$ ChangesZone | ValidCard$ Creature.YouCtrl | "
                  "Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ True | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n");
    const FlowSpec spec = specOf(face);
    EXPECT_EQ(spec.cost, "1");
    EXPECT_EQ(spec.triggerMode, "ChangesZone");
    EXPECT_TRUE(spec.thisTurn);
    EXPECT_FALSE(spec.nextTurn);
    EXPECT_EQ(spec.triggerParams.size(), 4); // ValidCard, Origin, Destination, ThisTurn
    EXPECT_TRUE(spec.isSupported());
}

TEST(FlowSpecDelayed, MissingExecuteSVarGivesReason)
{
    const CardFace face = parseFace("Name:Test Gone\n"
                                    "Types:Sorcery\n"
                                    "A:SP$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ Nowhere\n");
    const FlowSpec spec = specOf(face);
    EXPECT_FALSE(spec.isSupported());
    EXPECT_FALSE(spec.execute.resolved);
    EXPECT_EQ(spec.reasons, QStringList{"svar:missing:Nowhere"});
}

TEST(FlowSpecDelayed, NoModeOrExecute)
{
    const CardFace face = parseFace("Name:Test Bare\nTypes:Sorcery\nA:SP$ DelayedTrigger | Phase$ Upkeep\n");
    const FlowSpec spec = specOf(face);
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.reasons.contains("param:DelayedTrigger.Mode:missing"));
    EXPECT_TRUE(spec.reasons.contains("param:DelayedTrigger.Execute:missing"));
}

TEST(FlowSpecImmediate, WhenYouDo)
{
    const CardFace face = parseFace("Name:Test Imm\n"
                                    "Types:Creature Bear\n"
                                    "A:AB$ ImmediateTrigger | Cost$ Sac<1/Artifact> | Execute$ TrigCounter | "
                                    "TriggerDescription$ When you do, counter.\n"
                                    "SVar:TrigCounter:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ 1\n");
    const FlowSpec spec = specOf(face);
    EXPECT_EQ(spec.kind, FlowSpec::Kind::ImmediateTrigger);
    EXPECT_EQ(spec.line, "AB");
    EXPECT_TRUE(spec.triggerMode.isEmpty());
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.execute.ability.api, "PutCounter");
}

TEST(FlowSpecImmediate, UnlessCostIsUnsupported)
{
    const CardFace face = parseFace("Name:Test Unless\nTypes:Sorcery\n"
                                    "A:SP$ ImmediateTrigger | Execute$ Go | UnlessCost$ 2 | UnlessPayer$ You\n"
                                    "SVar:Go:DB$ Draw\n");
    const FlowSpec spec = specOf(face);
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.reasons.contains("param:ImmediateTrigger.UnlessCost"));
}

TEST(FlowSpecRepeat, PlayersCardsAndDefined)
{
    const CardFace face = parseFace("Name:Test Each\nTypes:Sorcery\n"
                                    "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBLose\n"
                                    "A:SP$ RepeatEach | RepeatCards$ Creature.YouCtrl | Zone$ Battlefield | "
                                    "RepeatSubAbility$ DBLose\n"
                                    "A:SP$ RepeatEach | DefinedCards$ Remembered | RepeatSubAbility$ DBLose\n"
                                    "SVar:DBLose:DB$ LoseLife | LifeAmount$ 1\n");
    const FlowSpec players = specOf(face, 0);
    EXPECT_EQ(players.repeatPlayers, "Opponent");
    EXPECT_TRUE(players.repeatSub.resolved);
    EXPECT_TRUE(players.isSupported());
    const FlowSpec cards = specOf(face, 1);
    EXPECT_EQ(cards.repeatCards, "Creature.YouCtrl");
    EXPECT_EQ(cards.repeatZone, "Battlefield");
    EXPECT_TRUE(cards.isSupported());
    EXPECT_EQ(specOf(face, 2).repeatDefined, "Remembered");
    EXPECT_TRUE(specOf(face, 2).isSupported());
}

TEST(FlowSpecRepeat, ProblemShapes)
{
    const CardFace face =
        parseFace("Name:Test Bad Each\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Missing\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatCards$ Card | RepeatSubAbility$ DBX\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBX | ChooseOrder$ You\n"
                  "A:SP$ RepeatEach | RepeatSubAbility$ DBX\n"
                  "SVar:DBX:DB$ Draw\n");
    EXPECT_EQ(specOf(face, 0).reasons, QStringList{"svar:missing:Missing"});
    EXPECT_TRUE(specOf(face, 1).reasons.contains("param:RepeatEach.what:ambiguous"));
    EXPECT_TRUE(specOf(face, 2).reasons.contains("param:RepeatEach.ChooseOrder"));
    EXPECT_TRUE(specOf(face, 3).reasons.contains("param:RepeatEach.what:missing"));
}

TEST(FlowSpecBranch, TrueAndFalse)
{
    const CardFace face = parseFace("Name:Test Branch\nTypes:Sorcery\n"
                                    "A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE3 | "
                                    "TrueSubAbility$ Big | FalseSubAbility$ Small\n"
                                    "A:SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Big\n"
                                    "SVar:X:Count$Valid Creature.YouCtrl\n"
                                    "SVar:Big:DB$ Draw | NumCards$ 2\n"
                                    "SVar:Small:DB$ Draw\n");
    const FlowSpec both = specOf(face, 0);
    EXPECT_EQ(both.branchSVar, "X");
    EXPECT_TRUE(both.branchSVarText.resolved);
    EXPECT_EQ(both.branchOp, "GE");
    EXPECT_EQ(both.branchOperand, "3");
    EXPECT_EQ(both.trueSub.ability.param("NumCards"), "2");
    EXPECT_EQ(both.falseSub.name, "Small");
    EXPECT_TRUE(both.isSupported());
    const FlowSpec onlyTrue = specOf(face, 1);
    EXPECT_FALSE(onlyTrue.falseSub.isSet());
    EXPECT_EQ(onlyTrue.branchOp, "GE");
    EXPECT_EQ(onlyTrue.branchOperand, "1");
    EXPECT_TRUE(onlyTrue.isSupported());
}

TEST(FlowSpecBranch, ConditionReadsTargetAndTriggerValues)
{
    const CardFace face = parseFace("Name:Test Branch Reads\nTypes:Sorcery\n"
                                    "A:SP$ Branch | BranchConditionSVar$ T | BranchConditionSVarCompare$ EQ1 | "
                                    "TrueSubAbility$ Big | FalseSubAbility$ Small\n"
                                    "A:SP$ Branch | BranchConditionSVar$ P | BranchConditionSVarCompare$ GE2 | "
                                    "TrueSubAbility$ Big\n"
                                    "SVar:T:Targeted$Valid Creature.Legendary\n"
                                    "SVar:P:TriggeredCard$CardPower\n"
                                    "SVar:Big:DB$ Draw | NumCards$ 2\n"
                                    "SVar:Small:DB$ Draw\n");
    const ScriptAbility viaTarget = face.abilities.value(0);
    const ScriptAbility viaTrigger = face.abilities.value(1);
    TriggerScope none;
    TriggerScope event;
    event.hasTriggeredCardFacts = true;
    event.hasTriggeredCard = true;
    // An earlier link's target is readable; without one the Branch stays manual.
    EXPECT_TRUE(BranchPlan::check(viaTarget, false, &face.svars, none, true).isEmpty());
    EXPECT_TRUE(
        BranchPlan::check(viaTarget, false, &face.svars, none, false).contains("param:Branch.BranchConditionSVar"));
    // The triggering permanent is readable inside a trigger's chain, not on a spell.
    EXPECT_TRUE(BranchPlan::check(viaTrigger, false, &face.svars, event, false).isEmpty());
    EXPECT_TRUE(
        BranchPlan::check(viaTrigger, false, &face.svars, none, false).contains("param:Branch.BranchConditionSVar"));
}

TEST(FlowSpecBranch, MissingPieces)
{
    const CardFace face = parseFace("Name:Test Bad Branch\nTypes:Sorcery\n"
                                    "A:SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Gone\n"
                                    "A:SP$ Branch | BranchConditionSVar$ Y | BranchConditionSVarCompare$ Maybe | "
                                    "TrueSubAbility$ Yes\n"
                                    "A:SP$ Branch | TrueSubAbility$ Yes\n"
                                    "SVar:Yes:DB$ Draw\n");
    const FlowSpec first = specOf(face, 0);
    EXPECT_TRUE(first.reasons.contains("svar:missing:X"));
    EXPECT_TRUE(first.reasons.contains("svar:missing:Gone"));
    EXPECT_TRUE(specOf(face, 1).reasons.contains("param:Branch.BranchConditionSVarCompare:Maybe"));
    EXPECT_TRUE(specOf(face, 2).reasons.contains("param:Branch.BranchConditionSVar:missing"));
}

TEST(FlowSpecChoice, ChoicesInOrder)
{
    const CardFace face = parseFace("Name:Test Choose\nTypes:Sorcery\n"
                                    "A:SP$ GenericChoice | Choices$ DBDraw,DBGain,DBNone | Defined$ You\n"
                                    "SVar:DBDraw:DB$ Draw\n"
                                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"
                                    "SVar:DBNone:DB$ Pump | NumAtt$ 1\n");
    const FlowSpec spec = specOf(face);
    ASSERT_EQ(spec.choices.size(), 3);
    EXPECT_EQ(spec.choices.at(1).name, "DBGain");
    EXPECT_EQ(spec.choices.at(1).ability.api, "GainLife");
    EXPECT_EQ(spec.defined, "You");
    EXPECT_TRUE(spec.isSupported());
}

TEST(FlowSpecChoice, MissingAndRandom)
{
    const CardFace face = parseFace("Name:Test Bad Choose\nTypes:Sorcery\n"
                                    "A:SP$ GenericChoice | Choices$ A,B\n"
                                    // RANDOM-PICKS: AtRandom$ True is read by the server; a named logic is not.
                                    "A:SP$ GenericChoice | Choices$ A | AtRandom$ Urza\n"
                                    "A:SP$ GenericChoice\n"
                                    "SVar:A:DB$ Draw\n");
    EXPECT_EQ(specOf(face, 0).reasons, QStringList{"svar:missing:B"});
    EXPECT_TRUE(specOf(face, 1).reasons.contains("param:GenericChoice.AtRandom"));
    EXPECT_TRUE(specOf(face, 2).reasons.contains("param:GenericChoice.Choices:missing"));
}

TEST(FlowSpecFlip, WinLoseHeadsTails)
{
    const CardFace face = parseFace("Name:Test Flip\nTypes:Sorcery\n"
                                    "A:AB$ FlipCoin | Cost$ T | WinSubAbility$ W | LoseSubAbility$ L\n"
                                    "A:AB$ FlipCoin | Cost$ T | WinSubAbility$ W\n"
                                    "A:AB$ FlipCoin | NoCall$ True | HeadsSubAbility$ W | TailsSubAbility$ L\n"
                                    "SVar:W:DB$ Draw\n"
                                    "SVar:L:DB$ LoseLife | LifeAmount$ 1\n");
    const FlowSpec both = specOf(face, 0);
    EXPECT_EQ(both.winSub.ability.api, "Draw");
    EXPECT_EQ(both.loseSub.ability.api, "LoseLife");
    EXPECT_TRUE(both.isSupported());
    EXPECT_TRUE(specOf(face, 1).isSupported());
    EXPECT_FALSE(specOf(face, 1).loseSub.isSet());
    const FlowSpec nocall = specOf(face, 2);
    EXPECT_TRUE(nocall.noCall);
    EXPECT_TRUE(nocall.headsSub.resolved);
    EXPECT_TRUE(nocall.tailsSub.resolved);
    EXPECT_TRUE(nocall.isSupported());
}

TEST(FlowSpecFlip, ProblemShapes)
{
    const CardFace face = parseFace("Name:Test Bad Flip\nTypes:Sorcery\n"
                                    "A:AB$ FlipCoin | WinSubAbility$ Gone\n"
                                    "A:AB$ FlipCoin | WinSubAbility$ W | FlipUntilYouLose$ True\n"
                                    "A:AB$ FlipCoin | SubAbility$ W\n"
                                    "A:AB$ FlipCoin | WinSubAbility$ W | HeadsSubAbility$ W\n"
                                    "SVar:W:DB$ Draw\n");
    EXPECT_EQ(specOf(face, 0).reasons, QStringList{"svar:missing:Gone"});
    EXPECT_TRUE(specOf(face, 1).reasons.contains("param:FlipCoin.FlipUntilYouLose"));
    EXPECT_TRUE(specOf(face, 2).reasons.contains("param:FlipCoin.result:missing"));
    EXPECT_TRUE(specOf(face, 3).reasons.contains("param:FlipCoin.result:ambiguous"));
}

TEST(FlowSpecRoll, ResultBuckets)
{
    const CardFace face =
        parseFace("Name:Test Roll\nTypes:Sorcery\n"
                  "A:SP$ RollDice | Sides$ 20 | ResultSubAbilities$ 1-9:Low,10-19:High,20:Crit,Else:Rest\n"
                  "A:SP$ RollDice | ResultSVar$ Result | SubAbility$ After\n"
                  "SVar:Low:DB$ Draw\nSVar:High:DB$ Draw\nSVar:Crit:DB$ Draw\nSVar:Rest:DB$ Draw\n"
                  "SVar:After:DB$ GainLife | LifeAmount$ Result\n");
    const FlowSpec buckets = specOf(face, 0);
    EXPECT_EQ(buckets.sides, "20");
    ASSERT_EQ(buckets.results.size(), 4);
    EXPECT_EQ(buckets.results.at(0).min, 1);
    EXPECT_EQ(buckets.results.at(0).max, 9);
    EXPECT_EQ(buckets.results.at(2).min, 20);
    EXPECT_EQ(buckets.results.at(2).max, 20);
    EXPECT_TRUE(buckets.results.at(3).isElse);
    EXPECT_TRUE(buckets.isSupported());
    const FlowSpec plain = specOf(face, 1);
    EXPECT_EQ(plain.sides, "6");
    EXPECT_EQ(plain.resultSVar, "Result");
    EXPECT_TRUE(plain.next.resolved);
    EXPECT_TRUE(plain.isSupported());
}

TEST(FlowSpecRoll, ProblemShapes)
{
    const CardFace face = parseFace("Name:Test Bad Roll\nTypes:Sorcery\n"
                                    "A:SP$ RollDice | Sides$ 20 | ResultSubAbilities$ 1-9:Gone\n"
                                    "A:SP$ RollDice | Sides$ X\n"
                                    "A:SP$ RollDice | Amount$ 2 | UseHighestRoll$ True\n"
                                    "A:SP$ RollDice | ResultSubAbilities$ 9-1:W,oops\n"
                                    "SVar:W:DB$ Draw\n");
    EXPECT_EQ(specOf(face, 0).reasons, QStringList{"svar:missing:Gone"});
    EXPECT_TRUE(specOf(face, 1).reasons.contains("param:RollDice.Sides:X"));
    EXPECT_TRUE(specOf(face, 2).reasons.contains("param:RollDice.UseHighestRoll"));
    EXPECT_TRUE(specOf(face, 3).reasons.contains("param:RollDice.ResultSubAbilities:9-1"));
    EXPECT_TRUE(specOf(face, 3).reasons.contains("param:RollDice.ResultSubAbilities:oops"));
}

TEST(FlowSpecFace, ParsesSVarAbilitiesAndIgnoresOthers)
{
    const CardFace face = parseFace("Name:Test Face\nTypes:Sorcery\n"
                                    "A:SP$ Draw | NumCards$ 1\n"
                                    "A:SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Chain\n"
                                    "SVar:X:Count$Valid Creature\n"
                                    "SVar:Chain:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Leaf\n"
                                    "SVar:Leaf:DB$ Draw\n");
    const QList<FlowSpec> specs = FlowSpec::parseFace(face);
    ASSERT_EQ(specs.size(), 2);
    EXPECT_EQ(specs.at(0).kind, FlowSpec::Kind::Branch);
    EXPECT_EQ(specs.at(1).kind, FlowSpec::Kind::RepeatEach);
    FlowSpec none;
    EXPECT_FALSE(FlowSpec::parse(face, face.abilities.value(0), none));
    EXPECT_FALSE(FlowSpec::isFlowApi("Draw"));
    EXPECT_EQ(FlowSpec::apiNames().size(), 7);
}

TEST(FlowSpecCorpus, RealScriptCounts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to count real scripts";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    struct Tally
    {
        int files = 0, full = 0, lines = 0, linesFull = 0;
        QHash<QString, int> reasons;
    };
    QHash<QString, Tally> tally;
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        QHash<QString, bool> fileFull; // api -> every spec of that api in this file is supported
        for (const CardFace &face : script->faces) {
            for (const FlowSpec &spec : FlowSpec::parseFace(face)) {
                Tally &t = tally[spec.api];
                ++t.lines;
                t.linesFull += spec.isSupported() ? 1 : 0;
                for (const QString &reason : spec.reasons) {
                    QString key = reason;
                    if (reason.startsWith(QLatin1String("svar:missing:"))) {
                        key = QStringLiteral("svar:missing");
                    }
                    t.reasons[key]++;
                }
                fileFull[spec.api] = fileFull.value(spec.api, true) && spec.isSupported();
            }
        }
        for (auto it = fileFull.cbegin(); it != fileFull.cend(); ++it) {
            Tally &t = tally[it.key()];
            ++t.files;
            t.full += it.value() ? 1 : 0;
        }
    }
    for (const QString &api : FlowSpec::apiNames()) {
        const Tally &t = tally[api];
        std::cout << "FLOW " << api.toStdString() << ": files " << t.files << ", fully parsed " << t.full
                  << ", lines " << t.lines << ", lines supported " << t.linesFull << "\n";
        QList<QPair<int, QString>> top;
        for (auto it = t.reasons.cbegin(); it != t.reasons.cend(); ++it) {
            top.append({it.value(), it.key()});
        }
        std::sort(top.begin(), top.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (int i = 0; i < qMin<qsizetype>(5, top.size()); ++i) {
            std::cout << "    " << top.at(i).first << " " << top.at(i).second.toStdString() << "\n";
        }
    }
    EXPECT_GT(tally["Branch"].full, 0);
}
