// t8-679: amounts read after an earlier effect. Scripts are copies of the card shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kMaestro =
    "Name:T\nManaCost:1 R\nTypes:Creature Goblin Bard\nPT:2/2\n"
    "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
    "Execute$ TrigPutCounter\n"
    "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBMana\n"
    "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Y | ConditionCheckSVar$ X | ConditionSVarCompare$ GE5\n"
    "SVar:X:TriggeredCard$CastTotalManaSpent\nSVar:Y:Count$CardPower\n";
} // namespace

// The server plans the source's +1/+1 counters ahead of the amount, so the power it reads is the one after them.
TEST(T8679AmountsAfterAnEarlierEffect, ASourcePowerAmountAfterItsOwnPlusCounterIsRead)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kMaestro));
    EXPECT_FALSE(r.contains(QStringLiteral("condition:after-putcounter"))) << r.join(' ').toStdString();
}

TEST(T8679AmountsAfterAnEarlierEffect, ACounterOnAnotherCardStaysManual)
{
    QString text = QString::fromLatin1(kMaestro);
    text.replace(QStringLiteral("Defined$ Self"), QStringLiteral("ValidTgts$ Creature"));
    EXPECT_TRUE(reasonsOf(text).contains(QStringLiteral("condition:after-putcounter")));
}

TEST(T8679AmountsAfterAnEarlierEffect, AnotherCounterKindStaysManual)
{
    QString text = QString::fromLatin1(kMaestro);
    text.replace(QStringLiteral("CounterType$ P1P1"), QStringLiteral("CounterType$ Charge"));
    EXPECT_TRUE(reasonsOf(text).contains(QStringLiteral("condition:after-putcounter")));
}

// A PutCounter the counter-defined handler runs plans no named counter, so the power amount stays manual.
TEST(T8679AmountsAfterAnEarlierEffect, AHandlerRoutedPutCounterStaysManual)
{
    for (const char *extra :
         {"RememberPut$ True", "RememberCards$ True", "Bolster$ 1", "Adapt$ 1", "Monstrosity$ 1",
          "CounterTypes$ P1P1,M1M1", "EachFromSource$ Self", "UpTo$ True", "RememberAmount$ True",
          "MaxFromEffect$ True", "EachExistingCounter$ True", "RandomType$ True", "CounterNumPerDefined$ Self"}) {
        QString text = QString::fromLatin1(kMaestro);
        text.replace(QStringLiteral("CounterNum$ 1 |"),
                     QStringLiteral("CounterNum$ 1 | ") + QString::fromLatin1(extra) + QStringLiteral(" |"));
        EXPECT_TRUE(reasonsOf(text).contains(QStringLiteral("condition:after-putcounter"))) << extra;
    }
}

namespace
{
const char *kSigil = "Name:S\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ Branch | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Choose | BranchConditionSVar$ X | "
                     "TrueSubAbility$ Damage3 | FalseSubAbility$ Damage1\n"
                     "SVar:Damage3:DB$ DealDamage | Defined$ Targeted | NumDmg$ 3 | SubAbility$ DBGain3Life\n"
                     "SVar:Damage1:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1 | SubAbility$ DBGain1Life\n"
                     "SVar:DBGain3Life:DB$ GainLife | LifeAmount$ 3\nSVar:DBGain1Life:DB$ GainLife | LifeAmount$ 1\n"
                     "SVar:X:Targeted$Valid Card.wasDealtNonCombatDamageThisTurn\n";
} // namespace

TEST(T8679AmountsAfterAnEarlierEffect, ATargetDealtNoncombatDamageThisTurnBranchIsRead)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kSigil));
    EXPECT_FALSE(r.contains(QStringLiteral("param:Branch.BranchConditionSVar"))) << r.join(' ').toStdString();
}
