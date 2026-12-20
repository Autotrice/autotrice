// t5a-remember-targets: `RememberTargets$ True` on a targeted effect. The target list is already known
// generically (every targeted link's arrows are read before it is planned), so the flag is judged once for
// every API instead of per effect, and the links after it may read `Defined$ Remembered`. Only a True flag
// on a link with its own `ValidTgts$` is read; another value, or a link with no target of its own, stays
// manual, and a family that already reads the key keeps its own check.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport supportOf(const QString &ability, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const QString &ability, const QString &extra = {})
{
    const FaceSupport support = supportOf(ability, extra);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &each : support.abilities) {
        out.append(each.reasons);
    }
    return out;
}

bool supported(const QString &ability, const QString &extra = {})
{
    const FaceSupport support = supportOf(ability, extra);
    if (!support.vetoReasons.isEmpty() || support.abilities.isEmpty()) {
        return false;
    }
    for (const AbilitySupport &each : support.abilities) {
        if (!each.supported) {
            return false;
        }
    }
    return true;
}

void expectSupported(const QString &ability, const QString &extra = {})
{
    EXPECT_TRUE(supported(ability, extra))
        << ability.toStdString() << " -> " << reasonsOf(ability, extra).join(", ").toStdString();
}

bool named(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

} // namespace

// Every effect that takes its own target may remember it: the flag is the same for all of them.
TEST(T5RememberTargets, EveryTargetedApiReadsIt)
{
    expectSupported(QStringLiteral("Destroy | ValidTgts$ Creature | RememberTargets$ True"));
    expectSupported(QStringLiteral("PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
                                   "RememberTargets$ True"));
    expectSupported(QStringLiteral("DealDamage | ValidTgts$ Creature | NumDmg$ 2 | RememberTargets$ True"));
    expectSupported(QStringLiteral("LoseLife | ValidTgts$ Player | LifeAmount$ 3 | RememberTargets$ True"));
    expectSupported(QStringLiteral("Pump | ValidTgts$ Creature | NumAtt$ +1 | RememberTargets$ True"));
    expectSupported(QStringLiteral("AlterAttribute | ValidTgts$ Creature | Attributes$ Suspected | "
                                   "RememberTargets$ True"));
    expectSupported(QStringLiteral("ChangeZoneAll | ValidTgts$ Player | Origin$ Battlefield | Destination$ Hand | "
                                   "ChangeType$ Creature | RememberTargets$ True"));
    expectSupported(QStringLiteral("Tap | ValidTgts$ Creature | RememberTargets$ True"));
    expectSupported(QStringLiteral("TapAll | ValidTgts$ Player | ValidCards$ Creature | RememberTargets$ True"));
    expectSupported(QStringLiteral("Untap | ValidTgts$ Creature | RememberTargets$ True"));
}

// The point of remembering: a later link of the same resolve reads the remembered cards.
TEST(T5RememberTargets, ALaterLinkReadsTheRememberedTargets)
{
    expectSupported(QStringLiteral("Destroy | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DB"),
                    QStringLiteral("SVar:DB:DB$ Pump | Defined$ Remembered | NumAtt$ +1\n"));
    expectSupported(QStringLiteral("Tap | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DB"),
                    QStringLiteral("SVar:DB:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
}

// Without the producer the later read is still refused: the flag, not the target alone, is what remembers.
TEST(T5RememberTargets, NoProducerStillRefusesTheRead)
{
    const QStringList why = reasonsOf(QStringLiteral("Destroy | ValidTgts$ Creature | SubAbility$ DB"),
                                      QStringLiteral("SVar:DB:DB$ Pump | Defined$ Remembered | NumAtt$ +1\n"));
    EXPECT_TRUE(named(why, QStringLiteral("defined:Pump.Remembered-without-producer")))
        << why.join(", ").toStdString();
}

// Only the True flag, and only on a link that has a target of its own, is read.
TEST(T5RememberTargets, ValueAndTargetAreRead)
{
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Destroy | ValidTgts$ Creature | RememberTargets$ False")),
                      QStringLiteral("param:Destroy.RememberTargets")));
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Destroy | Defined$ Self | RememberTargets$ True")),
                      QStringLiteral("param:Destroy.RememberTargets")));
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Tap | RememberTargets$ True")),
                      QStringLiteral("param:Tap.RememberTargets")));
}

// A family with its own RememberTargets reader keeps its own judgment.
TEST(T5RememberTargets, FamiliesKeepTheirOwnChecks)
{
    const QStringList move = reasonsOf(QStringLiteral("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                                      "Destination$ Exile | RememberTargets$ False"));
    EXPECT_TRUE(named(move, QStringLiteral("param:ChangeZone.RememberTargets"))) << move.join(", ").toStdString();
    const QStringList only =
        reasonsOf(QStringLiteral("TargetOnly | ValidTgts$ Creature | RememberTargets$ Sometimes"));
    EXPECT_TRUE(named(only, QStringLiteral("param:TargetOnly.RememberTargets"))) << only.join(", ").toStdString();
}
