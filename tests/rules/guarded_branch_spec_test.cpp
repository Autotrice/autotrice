// F1-5: built-in effects and Branch arms behind an earlier effect are measured when their step runs. The support check
// accepts exactly the forms the resolver can guard (docs/forge-rules.md, "Guarded effects"). Fixtures are made-up
// scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/branch_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}

bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-")) || reason.startsWith(QLatin1String("branch:after-"))) {
            return true;
        }
    }
    return false;
}

bool branchAfter(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("branch:after-"))) {
            return true;
        }
    }
    return false;
}

const QString kWipe = QStringLiteral("SP$ DestroyAll | ValidCards$ Creature | SubAbility$ B");
const QString kFork = QStringLiteral("DB$ Branch | BranchConditionSVar$ N | TrueSubAbility$ T | FalseSubAbility$ F");
const QString kGate = QStringLiteral(" | ConditionPresent$ Creature.YouCtrl | ConditionCompare$ GE1");
} // namespace

TEST(GuardedBranchSpec, BuiltInStepsBehindAnEarlierEffectAreAccepted)
{
    for (const char *step :
         {"DB$ Draw | NumCards$ 1", "DB$ GainLife | LifeAmount$ 2", "DB$ LoseLife | LifeAmount$ 2",
          "DB$ Mill | NumCards$ 2", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1",
          "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1",
          "DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_spirit | TokenOwner$ You",
          "DB$ Pump | Defined$ Self | NumAtt$ 1", "DB$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ 1"}) {
        const QString text = QString::fromLatin1(step) + kGate;
        EXPECT_FALSE(afterReason(reasonsOf(kWipe, {{"B", text}}))) << step;
    }
}

TEST(GuardedBranchSpec, AStepWithAFollowerThatReadsItsResultStaysManual)
{
    // a later link that is neither neutral nor under the same condition could be built on a result that never happened
    EXPECT_TRUE(afterReason(reasonsOf(kWipe, {{"B", "DB$ GainLife | LifeAmount$ 2" + kGate + " | SubAbility$ C"},
                                              {"C", "DB$ LoseLife | LifeAmount$ 1"}})));
    // one that touches nothing the step writes works the same either way (#3210)
    EXPECT_FALSE(afterReason(reasonsOf(
        kWipe, {{"B", "DB$ GainLife | LifeAmount$ 2" + kGate + " | SubAbility$ C"}, {"C", "DB$ Draw | NumCards$ 1"}})));
    EXPECT_FALSE(afterReason(reasonsOf(kWipe, {{"B", "DB$ GainLife | LifeAmount$ 2" + kGate + " | SubAbility$ C"},
                                               {"C", "DB$ Draw | NumCards$ 1" + kGate}})));
}

TEST(GuardedBranchSpec, PromptedOrRememberedStepsStayManual)
{
    for (const char *step : {"DB$ Draw | NumCards$ 1 | Optional$ True", "DB$ GainLife | LifeAmount$ X",
                             "DB$ PutCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1"}) {
        const QString text = QString::fromLatin1(step) + kGate;
        EXPECT_TRUE(afterReason(reasonsOf(kWipe, {{"B", text}, {"X", "Remembered$Amount"}}))) << step;
    }
}

TEST(GuardedBranchSpec, BranchWithGuardableArmsIsAccepted)
{
    const QMap<QString, QString> svars = {{"B", kFork},
                                          {"N", "Count$Valid Creature.YouCtrl"},
                                          {"T", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3"},
                                          {"F", "DB$ GainLife | LifeAmount$ 2"}};
    EXPECT_FALSE(branchAfter(reasonsOf(kWipe, svars)));
    // a neutral link after the Branch is fine
    QMap<QString, QString> tail = svars;
    tail["B"] = kFork + " | SubAbility$ Z";
    tail["Z"] = "DB$ Cleanup | ClearRemembered$ True";
    EXPECT_FALSE(branchAfter(reasonsOf(kWipe, tail)));
}

TEST(GuardedBranchSpec, BranchWithPromptedRememberedOrOptionalArmStillReportsBranchAfter)
{
    const QMap<QString, QString> base = {{"B", kFork},
                                         {"N", "Count$Valid Creature.YouCtrl"},
                                         {"T", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3"},
                                         {"F", "DB$ GainLife | LifeAmount$ 2"}};
    for (const char *arm :
         {"DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose", "DB$ GainLife | LifeAmount$ 2 | Optional$ True",
          "DB$ GainLife | LifeAmount$ R", "DB$ Sacrifice | SacValid$ Creature"}) {
        QMap<QString, QString> svars = base;
        svars["T"] = QString::fromLatin1(arm);
        svars["R"] = "Remembered$Amount";
        EXPECT_TRUE(branchAfter(reasonsOf(kWipe, svars))) << arm;
    }
    // a link after the Branch that changes something would be built on an arm that may not have run
    QMap<QString, QString> later = base;
    later["B"] = kFork + " | SubAbility$ Z";
    later["Z"] = "DB$ Draw | NumCards$ 1";
    EXPECT_TRUE(branchAfter(reasonsOf(kWipe, later)));
    // a count of the chain's own targets or remembered cards cannot be read again
    QMap<QString, QString> targeted = base;
    targeted["N"] = "Targeted$Valid Creature";
    EXPECT_TRUE(branchAfter(reasonsOf(QStringLiteral("SP$ DestroyAll | ValidCards$ Land | SubAbility$ B"), targeted)));
}

TEST(GuardedBranchSpec, BranchBeforeAnyWriteIsUnchanged)
{
    const QMap<QString, QString> svars = {{"B", kFork},
                                          {"N", "Count$Valid Creature.YouCtrl"},
                                          {"T", "DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose"},
                                          {"F", "DB$ GainLife | LifeAmount$ 2"}};
    EXPECT_FALSE(branchAfter(reasonsOf(QStringLiteral("SP$ GainLife | LifeAmount$ 1 | SubAbility$ B"), svars)));
}

TEST(GuardedBranchSpec, BranchMeasuredAfterAPutCounterWithRemoveAllAndDamageArm)
{
    const QString put = QStringLiteral("SP$ PutCounter | Defined$ Self | CounterType$ TIME | SubAbility$ B");
    const QMap<QString, QString> svars = {
        {"B", "DB$ Branch | BranchConditionSVar$ Count$CardCounters.TIME | "
              "BranchConditionSVarCompare$ GE3 | TrueSubAbility$ R"},
        {"R", "DB$ RemoveCounter | CounterType$ TIME | CounterNum$ All | SubAbility$ D"},
        {"D", "DB$ DealDamage | Defined$ Opponent | NumDmg$ 2"}};
    EXPECT_FALSE(branchAfter(reasonsOf(put, svars)));
}

TEST(GuardedBranchSpec, BranchMeasuredAfterAPutCounterWithTransformArm)
{
    const QString put = QStringLiteral("SP$ PutCounter | Defined$ Self | CounterType$ TIME | SubAbility$ B");
    const QMap<QString, QString> svars = {
        {"B", "DB$ Branch | BranchConditionSVar$ S | TrueSubAbility$ R"},
        {"S", "Count$Valid Card.Self+counters_GE5_TIME"},
        {"R", "DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ All | SubAbility$ T"},
        {"T", "DB$ SetState | Defined$ Self | Mode$ Transform | SubAbility$ U"},
        {"U", "DB$ Untap"}};
    EXPECT_FALSE(branchAfter(reasonsOf(put, svars)));
}

TEST(GuardedBranchSpec, BranchArmChoosesAPlayerThenActsOnThem)
{
    // the chosen player is named by the arm's own ChoosePlayer; the other arm has none
    const QMap<QString, QString> svars = {
        {"B", "DB$ Branch | BranchConditionSVar$ N | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ Pick | "
              "FalseSubAbility$ Gain"},
        {"N", "Count$AltCost.1.0"},
        {"Pick", "DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ Draw"},
        {"Draw", "DB$ Draw | Defined$ ChosenPlayer"},
        {"Gain", "DB$ GainLife | LifeAmount$ 2"}};
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Branch | BranchConditionSVar$ N | BranchConditionSVarCompare$ GE1 | "
                                         "TrueSubAbility$ Pick | FalseSubAbility$ Gain"),
                          svars)
                    .isEmpty());
    // a ChosenPlayer in the other arm, with nothing chosen there, is still refused
    QMap<QString, QString> bad = svars;
    bad["Gain"] = "DB$ Draw | Defined$ ChosenPlayer";
    EXPECT_FALSE(reasonsOf(QStringLiteral("SP$ Branch | BranchConditionSVar$ N | BranchConditionSVarCompare$ GE1 | "
                                          "TrueSubAbility$ Pick | FalseSubAbility$ Gain"),
                           bad)
                     .isEmpty());
}

TEST(GuardedBranchSpec, BranchCountsAPlaneswalkerSubtype)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Planeswalker.Bolas+YouCtrl"},
                                          {"T", "DB$ GainLife | LifeAmount$ 2"},
                                          {"F", "DB$ LoseLife | LifeAmount$ 2"}};
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ T | FalseSubAbility$ F"), svars)
            .isEmpty());
}

TEST(GuardedBranchSpec, BranchCountOfACommandZoneEffectStaysManual)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidCommand Effect.YouCtrl+namedApproachingSuns/LimitMax.2"},
                                          {"T", "DB$ GainLife | LifeAmount$ 2"},
                                          {"F", "DB$ LoseLife | LifeAmount$ 2"}};
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ T | FalseSubAbility$ F"), svars)
            .isEmpty());
}

TEST(GuardedBranchSpec, AnArmGateOfOnlyACompareKeyIsStillAnArmGate)
{
    for (const char *key : {"__ArmCheckSVar", "__ArmCompare", "__ArmOrOther"}) {
        const ScriptAbility link =
            ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1 | %1$ X").arg(QString::fromLatin1(key)));
        EXPECT_TRUE(BranchPlan::hasArmGate(link)) << key;
        EXPECT_FALSE(BranchPlan::hasArmGate(BranchPlan::withoutArmGate(link))) << key;
    }
    EXPECT_FALSE(BranchPlan::hasArmGate(ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1"))));
}

TEST(GuardedBranchSpec, GuardedBranchRefusesAnArmWhoseOwnGateIsOnlyACompare)
{
    for (const char *gate : {" | ConditionSVarCompare$ GE1", " | OrOtherConditionSVarCompare$ GE1"}) {
        const QMap<QString, QString> svars = {
            {"B", kFork},
            {"N", "Count$Valid Creature.YouCtrl"},
            {"T", QStringLiteral("DB$ LoseLife | LifeAmount$ 3") + QString::fromLatin1(gate)},
            {"F", "DB$ GainLife | LifeAmount$ 2"}};
        EXPECT_TRUE(branchAfter(reasonsOf(kWipe, svars))) << gate;
    }
}
