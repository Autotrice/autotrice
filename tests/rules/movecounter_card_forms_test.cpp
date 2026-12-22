// W23-4 MoveCounter: card-shaped forms still refused after the earlier slices (regression).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOfFace(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out = s.vetoReasons;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(MoveCounterCardForms, Shapes)
{
    const char *cards[] = {
        "A:AB$ MoveCounter | Cost$ 4 W | ValidTgts$ Permanent.YouCtrl | TargetMin$ 2 | TargetMax$ 2 | CounterType$ Any "
        "| CounterNum$ Any\n",
        "A:AB$ MoveCounter | Cost$ X T | Source$ Self | ValidTgts$ Artifact.Other | CounterType$ P1P1 | CounterNum$ X "
        "| SorcerySpeed$ True\nSVar:X:Count$xPaid\n",
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMove | "
        "OptionalDecider$ You\nSVar:TrigMove:DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ All | "
        "CounterNum$ All\n",
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
        "TrigMove\nSVar:TrigMove:DB$ MoveCounter | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | "
        "CounterNum$ X\nSVar:X:Count$CardCounters.P1P1\n",
        "A:AB$ MoveCounter | Cost$ T | Source$ Self | ValidTgts$ Creature | CheckSVar$ X | SVarCompare$ GE2 | "
        "CounterType$ SHIELD | CounterNum$ 1\nSVar:X:Count$ThisTurnEntered_Battlefield_Creature.YouCtrl\n",
    };
    for (const char *c : cards) {
        const QString script =
            QStringLiteral("Name:Test Artifact Alpha\nManaCost:2\nTypes:Artifact\n") + QString::fromLatin1(c);
        EXPECT_EQ(reasonsOfFace(script), QStringList{}) << c;
    }
}
