// F1-5: built-in effects and Branch arms behind an earlier effect are measured when their step runs. The support check
// accepts exactly the forms the resolver can guard (design-f1-step-conditions.md, Level 2). Fixtures are made-up
// scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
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
    for (const char *step : {"DB$ Draw | NumCards$ 1", "DB$ GainLife | LifeAmount$ 2", "DB$ LoseLife | LifeAmount$ 2",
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
    EXPECT_TRUE(afterReason(
        reasonsOf(kWipe, {{"B", "DB$ GainLife | LifeAmount$ 2" + kGate + " | SubAbility$ C"}, {"C", "DB$ Draw | NumCards$ 1"}})));
    EXPECT_FALSE(afterReason(reasonsOf(
        kWipe, {{"B", "DB$ GainLife | LifeAmount$ 2" + kGate + " | SubAbility$ C"}, {"C", "DB$ Draw | NumCards$ 1" + kGate}})));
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
    for (const char *arm : {"DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose",
                            "DB$ GainLife | LifeAmount$ 2 | Optional$ True", "DB$ GainLife | LifeAmount$ R",
                            "DB$ Sacrifice | SacValid$ Creature"}) {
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
