// Static lines below are made-up `S:` values in Forge syntax; no real card text is copied. With
// FORGE_CARDSFOLDER set, a census reads real scripts at runtime.

#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
StaticCondition parse(const char *line)
{
    return StaticCondition::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}
} // namespace

TEST(StaticCondition, UnconditionalIsYes)
{
    const StaticCondition c = parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1");
    EXPECT_FALSE(c.conditional);
    EXPECT_TRUE(c.isSupported());
    EXPECT_EQ(c.evaluate({}), Match::Yes);
}

TEST(StaticCondition, OtherModesAreNotConditions)
{
    const StaticCondition c = parse("Mode$ CantAttack | ValidCard$ Card.Self | IsPresent$ Gate.YouCtrl");
    EXPECT_FALSE(c.conditional);
}

TEST(StaticCondition, SVarCheckDefaultsToAtLeastOne)
{
    const StaticCondition c = parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 2 | CheckSVar$ X");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.svarName, "X");
    StaticConditionCounts counts;
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    counts.svar = 0;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.svar = 1;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
}

TEST(StaticCondition, EveryOperator)
{
    const struct
    {
        const char *line;
        int yes;
        int no;
    } cases[] = {
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ GE3", 3, 2},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ GT3", 4, 3},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ LE3", 3, 4},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ LT3", 2, 3},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ EQ0", 0, 1},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ NE0", 1, 0},
        {"Mode$ Continuous | CheckSVar$ X | SVarCompare$ GE10", 10, 9},
    };
    for (const auto &t : cases) {
        const StaticCondition c = parse(t.line);
        ASSERT_TRUE(c.isSupported()) << t.line;
        StaticConditionCounts counts;
        counts.svar = t.yes;
        EXPECT_EQ(c.evaluate(counts), Match::Yes) << t.line;
        counts.svar = t.no;
        EXPECT_EQ(c.evaluate(counts), Match::No) << t.line;
    }
}

TEST(StaticCondition, CountExpressionIsKeptAsWritten)
{
    const StaticCondition c =
        parse("Mode$ Continuous | CheckSVar$ Count$CommittedCrimeThisTurn.1.0 | SVarCompare$ GE1");
    EXPECT_TRUE(c.isSupported());
    EXPECT_EQ(c.svarName, "Count$CommittedCrimeThisTurn.1.0");
}

TEST(StaticCondition, CommittedCrimeCountReadsTheTurnHistory)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ Count$CommittedCrimeThisTurn.1.0");
    ASSERT_TRUE(c.isSupported());
    auto history = std::make_shared<TurnHistory>();
    BoardView board;
    board.turnHistory = history;
    board.viewerId = 7;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
    history->crimes[7] = 1;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    history->crimes[8] = 1; // someone else's crime does not count
    board.viewerId = 9;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
}

TEST(StaticCondition, SVarOperand)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ GTY");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.svarCompare.operandSVar, "Y");
    StaticConditionCounts counts;
    counts.svar = 5;
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    counts.svarOperand = 4;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
    counts.svarOperand = 5;
    EXPECT_EQ(c.evaluate(counts), Match::No);
}

TEST(StaticCondition, PresenceWithCompare)
{
    const StaticCondition c = parse(
        "Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | IsPresent$ Artifact.YouCtrl | PresentCompare$ GE3");
    ASSERT_TRUE(c.isSupported());
    EXPECT_TRUE(c.hasPresence);
    EXPECT_EQ(c.presentZone, "Battlefield");
    StaticConditionCounts counts;
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    counts.present = 2;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.present = 3;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
}

TEST(StaticCondition, PresenceDefaultsToAtLeastOneAndZoneCanBeGraveyard)
{
    const StaticCondition c = parse("Mode$ Continuous | IsPresent$ Creature.YouOwn | PresentZone$ Graveyard");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.presentZone, "Graveyard");
    StaticConditionCounts counts;
    counts.present = 0;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.present = 1;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
}

TEST(StaticCondition, BothPartsMustHold)
{
    const StaticCondition c =
        parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ GE2 | IsPresent$ Land.YouCtrl | PresentCompare$ EQ0");
    ASSERT_TRUE(c.isSupported());
    StaticConditionCounts counts;
    counts.svar = 2;
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    counts.present = 1;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.present = 0;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
    counts.svar = 1;
    EXPECT_EQ(c.evaluate(counts), Match::No);
}

TEST(StaticCondition, NamedConditionIsUnsupportedAndUnknown)
{
    const StaticCondition c =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ TestNeverSupported");
    EXPECT_TRUE(c.conditional);
    EXPECT_FALSE(c.isSupported());
    EXPECT_TRUE(c.reasons.contains("param:Continuous.Condition"));
    StaticConditionCounts counts;
    counts.svar = 1;
    counts.present = 1;
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
}

TEST(StaticCondition, UnsupportedShapesReportReasons)
{
    EXPECT_TRUE(parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ ZZ3").reasons.contains("compare:ZZ3"));
    EXPECT_TRUE(parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ GE").reasons.contains("compare:GE"));
    EXPECT_TRUE(parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Stack").reasons.contains("zone:Stack"));
    EXPECT_TRUE(
        parse("Mode$ Continuous | IsPresent$ Card | IsPresent3$ Card").reasons.contains("param:Continuous.IsPresent3"));
    EXPECT_TRUE(
        parse("Mode$ Continuous | ThirdSVarCompare$ GE2").reasons.contains("param:Continuous.ThirdSVarCompare"));
    EXPECT_TRUE(parse("Mode$ Continuous | SVarCompare$ GE2").reasons.contains("param:Continuous.SVarCompare"));
    EXPECT_TRUE(parse("Mode$ Continuous | PresentCompare$ GE2").reasons.contains("param:Continuous.PresentCompare"));
}

TEST(StaticCondition, SecondSVarIsAndedWithTheFirst)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ X | CheckSecondSVar$ Y | SecondSVarCompare$ GE2");
    EXPECT_TRUE(c.isSupported());
    EXPECT_TRUE(c.hasSecondSVarCheck);
    StaticConditionCounts counts;
    counts.svar = 1;
    counts.secondSvar = 2;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
    counts.secondSvar = 1;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.secondSvar = 2;
    counts.svar = 0;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.svar = 1;
    counts.secondSvar.reset();
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    EXPECT_TRUE(
        parse("Mode$ Continuous | SecondSVarCompare$ GE2").reasons.contains("param:Continuous.SecondSVarCompare"));
}

TEST(StaticCondition, CompareHelper)
{
    ConditionCompare c;
    c.op = ConditionCompare::NE;
    EXPECT_TRUE(c.test(1, 2));
    EXPECT_FALSE(c.test(2, 2));
}

// R6b: Forge writes the operand of SVarCompare$ / PresentCompare$ as an inline count expression too
// (`GECount$OppGreatestLifeTotal`), not only as a literal or a plain SVar name.
TEST(StaticCondition, CompareOperandMayBeACountExpression)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ GECount$OppGreatestLifeTotal");
    ASSERT_TRUE(c.isSupported()) << c.reasons.join(',').toStdString();
    EXPECT_EQ(c.svarCompare.op, ConditionCompare::GE);
    EXPECT_EQ(c.svarCompare.operandSVar, QStringLiteral("Count$OppGreatestLifeTotal"));
    const QMap<QString, QString> svars{{"X", "Count$YourLifeTotal"}};
    EXPECT_TRUE(c.unmeasurable(svars).isEmpty()) << c.unmeasurable(svars).join(',').toStdString();
    StaticConditionCounts counts;
    counts.svar = 40;
    counts.svarOperand = 41;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.svarOperand = 40;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
    counts.svarOperand.reset();
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
}

// R6b: Count$OppGreatestLifeTotal is the biggest life total among your opponents, read in a condition.
TEST(StaticCondition, OppGreatestLifeTotalOperand)
{
    const StaticCondition c =
        parse("Mode$ Continuous | CheckSVar$ Count$YourLifeTotal | SVarCompare$ GECount$OppGreatestLifeTotal");
    ASSERT_TRUE(c.isSupported()) << c.reasons.join(',').toStdString();
    BoardView board;
    board.yourLife = 40;
    board.playerStats = {{true, 40, 0, 0, 7, {}}, {false, 45, 0, 0, 0, {}}, {false, 38, 0, 0, 0, {}}};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
    board.playerStats[1].life = 39;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.playerStats[1].life.reset(); // one unknown opponent life makes it unknown
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
}

// R6b: Count$MaxSpeed.A.B is A at max speed (4) and B below it.
TEST(StaticCondition, MaxSpeedCount)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ Count$MaxSpeed.2.1 | SVarCompare$ GE2");
    ASSERT_TRUE(c.isSupported()) << c.reasons.join(',').toStdString();
    BoardView board;
    board.yourSpeed = 4;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.yourSpeed = 3;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
    board.yourSpeed.reset();
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
}

// R6b: PlayerCountOpponents$LowestValid is the fewest matching permanents one opponent controls.
TEST(StaticCondition, LowestOpponentControlledCount)
{
    const StaticCondition c = parse("Mode$ Continuous | CheckSVar$ X | SVarCompare$ EQ0");
    const QMap<QString, QString> svars{{"X", "PlayerCountOpponents$LowestValid Creature.YouCtrl"}};
    EXPECT_TRUE(c.unmeasurable(svars).isEmpty()) << c.unmeasurable(svars).join(',').toStdString();
    BoardView board;
    board.allOpponentIds = {1, 2};
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    board.battlefield = {creature, creature};
    board.battlefieldControllers = {1, 1};
    EXPECT_EQ(c.measure(board, svars).svar, 0);
    board.battlefieldControllers = {1, 2};
    EXPECT_EQ(c.measure(board, svars).svar, 1);
}

// Real-script census. Skipped unless FORGE_CARDSFOLDER is set.
TEST(StaticCondition, RealScriptCensus)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to count real scripts";
    }
    int conditional = 0, supported = 0;
    QMap<QString, int> why;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        for (const QByteArray &raw : file.readAll().split('\n')) {
            const QString line = QString::fromUtf8(raw).trimmed();
            if (!line.startsWith(QLatin1String("S:"))) {
                continue;
            }
            const StaticCondition c = StaticCondition::parse(ScriptAbility::parse(line.mid(2)));
            if (!c.conditional) {
                continue;
            }
            ++conditional;
            if (c.isSupported()) {
                ++supported;
            }
            for (const QString &r : c.reasons) {
                ++why[r];
            }
        }
    }
    std::cout << "conditional Continuous statics: " << conditional << ", parse: " << supported << "\n";
    for (auto r = why.cbegin(); r != why.cend(); ++r) {
        std::cout << "    " << r.key().toStdString() << " x" << r.value() << "\n";
    }
    EXPECT_GT(conditional, 0);
}

TEST(StaticCondition, MeasuresCountersAmongMatchingPermanents)
{
    // Tom Bombadil: four or more lore counters among Sagas you control.
    const QMap<QString, QString> svars{{"X", "Count$Valid Saga.YouCtrl$CardCounters.LORE"}};
    const StaticCondition condition = StaticCondition::parse(ScriptAbility::parse(
        "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Hexproof | CheckSVar$ X | SVarCompare$ GE4"));
    ASSERT_TRUE(condition.isSupported());
    EXPECT_TRUE(condition.unmeasurable(svars).isEmpty());

    const auto saga = [](int lore, bool mine, int other = 0) {
        CardFacts facts;
        facts.typesKnown = true;
        facts.types = {"Enchantment", "Saga"};
        facts.youControl = mine;
        facts.counters["LORE"] = lore;
        if (other) {
            facts.counters["TIME"] = other;
        }
        return facts;
    };
    BoardView board;
    board.battlefield = {saga(2, true), saga(1, true, 9), saga(7, false)};
    EXPECT_EQ(condition.evaluate(condition.measure(board, svars)), Match::No); // 3 lore counters
    board.battlefield.append(saga(1, true));
    EXPECT_EQ(condition.evaluate(condition.measure(board, svars)), Match::Yes); // 4
    board.battlefield[0].typesMutable = true;
    EXPECT_EQ(condition.evaluate(condition.measure(board, svars)), Match::Unknown);
}

TEST(StaticCondition, MeasuresPresenceInAZone)
{
    const StaticCondition condition = StaticCondition::parse(
        ScriptAbility::parse("Mode$ Continuous | AddPower$ 1 | IsPresent$ Creature.YouCtrl | PresentCompare$ GE2"));
    ASSERT_TRUE(condition.isSupported());
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    creature.youControl = true;
    BoardView board;
    board.battlefield = {creature};
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    board.battlefield.append(creature);
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
}

TEST(StaticCondition, MissingSVarIsUnmeasurable)
{
    const StaticCondition condition = StaticCondition::parse(
        ScriptAbility::parse("Mode$ Continuous | AddPower$ 1 | CheckSVar$ Nope | SVarCompare$ GE1"));
    EXPECT_FALSE(condition.unmeasurable({}).isEmpty());
    EXPECT_EQ(condition.evaluate(condition.measure(BoardView(), {})), Match::Unknown);
}

TEST(StaticCondition, UnknownNamedConditionNamesItself)
{
    const StaticCondition c =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ TestNeverSupported");
    EXPECT_TRUE(c.reasons.contains("condition:TestNeverSupported"));
}

TEST(StaticCondition, PlayerTurnAndNotPlayerTurn)
{
    const StaticCondition mine = parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ PlayerTurn");
    const StaticCondition theirs =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ NotPlayerTurn");
    ASSERT_TRUE(mine.isSupported());
    BoardView board;
    EXPECT_EQ(mine.evaluate(mine.measure(board, {})), Match::Unknown); // the server did not say whose turn it is
    board.yourTurn = true;
    EXPECT_EQ(mine.evaluate(mine.measure(board, {})), Match::Yes);
    EXPECT_EQ(theirs.evaluate(theirs.measure(board, {})), Match::No);
    board.yourTurn = false;
    EXPECT_EQ(mine.evaluate(mine.measure(board, {})), Match::No);
    EXPECT_EQ(theirs.evaluate(theirs.measure(board, {})), Match::Yes);
}

TEST(StaticCondition, ThresholdHellbentMetalcraftDelirium)
{
    BoardView board;
    const StaticCondition threshold =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ Threshold");
    const StaticCondition hellbent =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ Hellbent");
    const StaticCondition metal = parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ Metalcraft");
    const StaticCondition delirium =
        parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | Condition$ Delirium");
    EXPECT_EQ(threshold.evaluate(threshold.measure(board, {})), Match::No);
    EXPECT_EQ(hellbent.evaluate(hellbent.measure(board, {})), Match::Yes);
    board.yourHandSize = 1;
    EXPECT_EQ(hellbent.evaluate(hellbent.measure(board, {})), Match::No);
    for (const char *type : {"Land", "Creature", "Artifact", "Instant", "Land", "Land", "Land"}) {
        CardFacts card;
        card.typesKnown = true;
        card.types = {QString::fromLatin1(type)};
        board.yourGraveyard.append(card);
    }
    EXPECT_EQ(threshold.evaluate(threshold.measure(board, {})), Match::Yes);
    EXPECT_EQ(delirium.evaluate(delirium.measure(board, {})), Match::Yes); // land, creature, artifact, instant
    board.yourGraveyard.removeLast();
    board.yourGraveyard.removeLast();
    board.yourGraveyard.removeLast();
    board.yourGraveyard.removeLast(); // land, creature, artifact left
    EXPECT_EQ(delirium.evaluate(delirium.measure(board, {})), Match::No);
    EXPECT_EQ(threshold.evaluate(threshold.measure(board, {})), Match::No);
    for (int i = 0; i < 3; ++i) {
        CardFacts artifact;
        artifact.typesKnown = true;
        artifact.types = {QStringLiteral("Artifact")};
        artifact.youControl = true;
        board.battlefield.append(artifact);
        EXPECT_EQ(metal.evaluate(metal.measure(board, {})), i == 2 ? Match::Yes : Match::No);
    }
}

TEST(StaticCondition, PresentPlayerHandAndSecondPresence)
{
    EXPECT_TRUE(parse("Mode$ Continuous | IsPresent$ Creature | PresentPlayer$ You").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | IsPresent$ Creature | PresentZone$ Hand").isSupported());
    // PresentDefined$ Remembered names the source's remembered cards, in whatever zone they are now (T6 #2164).
    EXPECT_TRUE(parse("Mode$ Continuous | IsPresent$ Card | PresentDefined$ Remembered").isSupported());
    const StaticCondition hand =
        parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Hand | PresentPlayer$ Opponent | PresentCompare$ GE5 "
              "| IsPresent2$ Card.YouOwn | PresentZone2$ Hand | PresentCompare2$ EQ0");
    ASSERT_TRUE(hand.isSupported());
    BoardView board;
    board.oppHandSizes = {2, 3};
    board.yourHandSize = 0;
    EXPECT_EQ(hand.evaluate(hand.measure(board, {})), Match::Yes);
    board.yourHandSize = 1;
    EXPECT_EQ(hand.evaluate(hand.measure(board, {})), Match::No);
}

TEST(StaticCondition, MonarchAndFatefulHourReadTheBoard)
{
    const StaticCondition monarch = parse("Mode$ Continuous | Condition$ Monarch");
    ASSERT_TRUE(monarch.isSupported());
    BoardView board;
    EXPECT_EQ(monarch.evaluate(monarch.measure(board, {})), Match::Unknown);
    board.youAreMonarch = true;
    EXPECT_EQ(monarch.evaluate(monarch.measure(board, {})), Match::Yes);

    const StaticCondition fateful = parse("Mode$ Continuous | Condition$ FatefulHour");
    ASSERT_TRUE(fateful.isSupported());
    EXPECT_EQ(fateful.evaluate(fateful.measure(board, {})), Match::Unknown);
    board.yourLife = 5;
    EXPECT_EQ(fateful.evaluate(fateful.measure(board, {})), Match::Yes);
    board.yourLife = 6;
    EXPECT_EQ(fateful.evaluate(fateful.measure(board, {})), Match::No);
}

TEST(StaticCondition, TypeGrantsAndPtStaticsShareTheGate)
{
    const TypeGrant types = TypeGrant::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | AddType$ Creature")));
    EXPECT_TRUE(types.supported());
    EXPECT_EQ(types.condition.named, "PlayerTurn");
    EXPECT_FALSE(TypeGrant::parse(ScriptAbility::parse(QStringLiteral(
                                      "Mode$ Continuous | AffectedDefined$ Self | CheckSVar$ X | AddType$ Angel")))
                     .supported()); // no SVar to measure
    const PtStatic pt =
        PtStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1 | "
                                                            "IsPresent$ Creature | PresentPlayer$ Opponent")),
                        {});
    EXPECT_EQ(pt.kind, PtStatic::Additive);
    EXPECT_EQ(pt.condition.presentPlayer, "Opponent");
}

TEST(StaticCondition, PresenceInExileCountsListedCards)
{
    const StaticCondition c = parse("Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | AddToughness$ 2 | "
                                    "IsPresent$ Card.OppOwn | PresentZone$ Exile");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.presentZone, "Exile");
    BoardView board;
    // The board did not list exile: the count is unknown, not zero.
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
    board.exileKnown = true;
    CardFacts mine;
    mine.ownerKnown = true;
    mine.youOwn = true;
    CardFacts theirs;
    theirs.ownerKnown = true;
    board.yourExile = {mine};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
    board.oppExiles = {theirs};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
}

TEST(StaticCondition, PresentZoneListCountsEveryZone)
{
    const StaticCondition c =
        parse("Mode$ Continuous | IsPresent$ Desert.YouCtrl | PresentZone$ Battlefield,Graveyard");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.presentZone, "Battlefield,Graveyard");
    BoardView board;
    CardFacts desert;
    desert.typesKnown = true;
    desert.types = {QStringLiteral("Land"), QStringLiteral("Desert")};
    desert.youControl = true;
    board.battlefield = {desert};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.battlefield.clear();
    board.yourGraveyard = {desert};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.yourGraveyard.clear();
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
}

TEST(StaticCondition, PresentPlayerFiltersTheExile)
{
    const StaticCondition c =
        parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Exile | PresentPlayer$ Opponent");
    ASSERT_TRUE(c.isSupported());
    BoardView board;
    board.exileKnown = true;
    CardFacts card;
    board.yourExile = {card};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
    board.oppExiles = {card};
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
}

TEST(StaticCondition, UnlistedPresentZonesStayManual)
{
    EXPECT_TRUE(parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Stack").reasons.contains("zone:Stack"));
    EXPECT_TRUE(parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Library").reasons.contains("zone:Library"));
    EXPECT_TRUE(
        parse("Mode$ Continuous | IsPresent$ Card | PresentZone$ Battlefield,Ante").reasons.contains("zone:Ante"));
}

namespace
{
QStringList continuousReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(QString::fromUtf8(line)), reasons);
    return reasons;
}
} // namespace

TEST(StaticCondition, EffectZoneCommandHostsKeywordAndPtStatics)
{
    // A vanguard/plane/commander static applies from the command zone: keyword and P/T grants are read there.
    const QStringList keyword =
        continuousReasons("Mode$ Continuous | EffectZone$ Command | Affected$ Creature | AddKeyword$ Exalted");
    EXPECT_TRUE(keyword.isEmpty()) << keyword.join(',').toStdString();
    const QStringList pt = continuousReasons(
        "Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2");
    EXPECT_TRUE(pt.isEmpty()) << pt.join(',').toStdString();
}

TEST(StaticCondition, EffectZoneCommandHostsGrantedAbilities)
{
    const QStringList reasons =
        continuousReasons("Mode$ Continuous | EffectZone$ Command | Affected$ Creature | AddAbility$ AnyMana",
                          {{"AnyMana", "AB$ Mana | Cost$ T | Produced$ Any"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(StaticCondition, EffectZoneCommandDoesNotHostUnreadKeys)
{
    // A hidden keyword has no reader, so the line stays manual and names the key; the zone is reported too
    // because nothing hosted it.
    const QStringList reasons = continuousReasons(
        "Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddHiddenKeyword$ CARDNAME must be "
        "blocked if able.");
    EXPECT_TRUE(reasons.contains("static-param:Continuous.AddHiddenKeyword")) << reasons.join(',').toStdString();
}

TEST(StaticCondition, EffectZoneStackHostsStackGrants)
{
    // A spell's own static works from the stack (Bloodbraid Marauder's delirium line).
    const QStringList reasons =
        continuousReasons("Mode$ Continuous | EffectZone$ Stack | Affected$ Card.Self | AffectedZone$ Stack | "
                          "AddKeyword$ Cascade | Condition$ Delirium");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(StaticCondition, ThirdSVarIsAndedWithTheOthers)
{
    const StaticCondition c =
        parse("Mode$ Continuous | CheckSVar$ X | CheckSecondSVar$ Y | CheckThirdSVar$ Z | ThirdSVarCompare$ GE2");
    EXPECT_TRUE(c.isSupported()) << c.reasons.join(',').toStdString();
    EXPECT_TRUE(c.hasThirdSVarCheck);
    StaticConditionCounts counts;
    counts.svar = 1;
    counts.secondSvar = 1;
    counts.thirdSvar = 2;
    EXPECT_EQ(c.evaluate(counts), Match::Yes);
    counts.thirdSvar = 1;
    EXPECT_EQ(c.evaluate(counts), Match::No);
    counts.thirdSvar.reset();
    EXPECT_EQ(c.evaluate(counts), Match::Unknown);
    EXPECT_TRUE(
        parse("Mode$ Continuous | ThirdSVarCompare$ GE2").reasons.contains("param:Continuous.ThirdSVarCompare"));
}

TEST(StaticCondition, CombatReferencesInIsPresentAreRead)
{
    const StaticCondition c = parse("Mode$ Continuous | IsPresent$ Creature.blockingSource");
    ASSERT_TRUE(c.isSupported()) << c.reasons.join(',').toStdString();
    BoardView board;
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {QStringLiteral("Creature")};
    board.battlefield = {creature};
    // The facts did not read the combat state: the presence stays unknown, not zero.
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
    board.battlefield[0].blockingSourceKnown = true;
    board.battlefield[0].blockingSource = true;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
}

TEST(StaticCondition, DifferentCounterKinds)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$DifferentCounterKinds_Permanent.YouCtrl"), {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    CardFacts a;
    a.typesKnown = true;
    a.types = {QStringLiteral("Creature")};
    a.youControl = true;
    a.countersKnown = true;
    a.counters = {{QStringLiteral("P1P1"), 2}};
    CardFacts b = a;
    b.counters = {{QStringLiteral("P1P1"), 1}, {QStringLiteral("LORE"), 1}};
    board.battlefield = {a, b};
    EXPECT_EQ(expr.evaluate(board), 2);
    b.countersKnown = false; // an unnamed counter could be a new kind
    board.battlefield = {a, b};
    EXPECT_FALSE(expr.evaluate(board).has_value());
}

TEST(StaticCondition, EnchantedControllerCreatures)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$EnchantedControllerCreatures"), {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    board.opponentCount = 1;
    CardFacts host;
    host.youControl = true;
    host.typesKnown = true;
    host.types = {QStringLiteral("Creature")};
    board.attachedHostCard = host;
    CardFacts mine;
    mine.youControl = true;
    mine.typesKnown = true;
    mine.types = {QStringLiteral("Creature")};
    CardFacts theirs;
    theirs.youControl = false;
    theirs.typesKnown = true;
    theirs.types = {QStringLiteral("Creature")};
    CardFacts rock;
    rock.youControl = true;
    rock.typesKnown = true;
    rock.types = {QStringLiteral("Artifact")};
    board.battlefield = {mine, theirs, rock};
    EXPECT_EQ(expr.evaluate(board), 1);
    board.attachedHostCard->youControl = false;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.opponentCount = 2; // which opponent controls the host is unknown
    EXPECT_FALSE(expr.evaluate(board).has_value());
}

TEST(StaticCondition, SecondMostProminentColor)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$SecondMostProminentColor Permanent.!token"), {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    const auto card = [](const QStringList &colors) {
        CardFacts facts;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        facts.tokenKnown = true;
        facts.colorsKnown = true;
        facts.colors = colors;
        return facts;
    };
    BoardView board;
    board.battlefield = {card({QStringLiteral("White")}), card({QStringLiteral("White")}),
                         card({QStringLiteral("Blue")})};
    EXPECT_EQ(expr.evaluate(board), 1);
    board.battlefield = {card({QStringLiteral("White")}), card({QStringLiteral("Blue")})};
    EXPECT_EQ(expr.evaluate(board), 1); // tied for most common: the second value equals the first
    board.battlefield = {card({QStringLiteral("White")})};
    EXPECT_EQ(expr.evaluate(board), 0);
    board.battlefield = {card({})};
    board.battlefield[0].colorsKnown = false;
    EXPECT_FALSE(expr.evaluate(board).has_value());
}

TEST(StaticCondition, LowestValidLibraryIsTheSmallestLibrary)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("PlayerCountPlayers$LowestValidLibrary Card.YouOwn"), {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    PlayerStats mine;
    mine.you = true;
    mine.library = 12;
    PlayerStats theirs;
    theirs.library = 7;
    board.playerStats = {mine, theirs};
    EXPECT_EQ(expr.evaluate(board), 7);
}
