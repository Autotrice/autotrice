// t8-385 Condition gates: branches (part 2). A LosesGame / WinsGame Branch arm offers a concede prompt while planning,
// so it is not prompt-free: t8-1007 (branchPausable) leaves such a Branch manual (Strixhaven Stadium keeps reporting
// branch:after-putcounter).
// Lorehold Excavation (a Branch on a milled land) is clean. Nine-Fingers Keene stays manual too.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

bool hasBranchAfter(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("branch:after-"))) {
            return true;
        }
    }
    return false;
}

QString stadiumWithArm(const char *arm)
{
    return QStringLiteral(
               "Name:Test Stadium\nManaCost:3\nTypes:Artifact\n"
               "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | CombatDamage$ True | "
               "Execute$ TrigPutCounter | TriggerZones$ Battlefield\n"
               "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | "
               "SubAbility$ DBBranch\n"
               "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE10 | "
               "TrueSubAbility$ DBArm\n"
               "SVar:X:Count$CardCounters.POINT\n"
               "SVar:DBArm:") +
           QString::fromLatin1(arm) + QLatin1Char('\n');
}
} // namespace

TEST(T8_385ConditionGatesBranchesP2, StrixhavenStadiumBranchAfterPutCounter)
{
    const QString text = stadiumWithArm(
        "DB$ RemoveCounter | Defined$ Self | CounterType$ POINT | CounterNum$ All | SubAbility$ DBLoses\n"
        "SVar:DBLoses:DB$ LosesGame | Defined$ TriggeredTarget");
    // The LosesGame link offers the concede question, so the Branch is not planned after a pause: it stays manual.
    EXPECT_TRUE(hasBranchAfter(reasonsOf(text)));
}

TEST(T8_385ConditionGatesBranchesP2, LosesGameArmStaysManualItOffersAConcedePrompt)
{
    EXPECT_TRUE(hasBranchAfter(reasonsOf(stadiumWithArm("DB$ LosesGame | Defined$ You"))));
    EXPECT_TRUE(hasBranchAfter(reasonsOf(stadiumWithArm("DB$ WinsGame | Defined$ You"))));
}

TEST(T8_385ConditionGatesBranchesP2, AnArmThatAsksStaysManual)
{
    // Scry plans a prompt ahead of the gate.
    EXPECT_TRUE(hasBranchAfter(reasonsOf(stadiumWithArm("DB$ Scry | ScryNum$ 1"))));
}

TEST(T8_385ConditionGatesBranchesP2, LoreholdExcavationBranchAfterMill)
{
    const QString text = QStringLiteral(
        "Name:Test Excavation\nManaCost:R W\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMill\n"
        "SVar:TrigMill:DB$ Mill | NumCards$ 1 | RememberMilled$ True | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
        "TrueSubAbility$ GainLife | FalseSubAbility$ DealDamage | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Remembered$Valid Land\n"
        "SVar:GainLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
        "SVar:DealDamage:DB$ DamageAll | ValidPlayers$ Player.Opponent | NumDmg$ 1\n");
    EXPECT_FALSE(hasBranchAfter(reasonsOf(text))) << reasonsOf(text).join(' ').toStdString();
}
