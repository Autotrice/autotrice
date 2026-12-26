// Branch: BranchConditionSVar and compare forms. Pins the Count$ conditions and compares the Branch check accepts,
// and the ones it still refuses. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &branch, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Branch | ") + branch +
        QStringLiteral(" | TrueSubAbility$ T | FalseSubAbility$ F\nSVar:T:DB$ GainLife | LifeAmount$ 2\n"
                       "SVar:F:DB$ GainLife | LifeAmount$ 1\n") +
        svars + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    EXPECT_EQ(s.abilities.size(), 1);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : s.abilities[0].reasons;
}

QStringList withCompare(const char *compare, const char *x, const char *extra = "")
{
    return reasonsFor(
        QStringLiteral("BranchConditionSVar$ X | BranchConditionSVarCompare$ ") + QString::fromLatin1(compare),
        QStringLiteral("SVar:X:") + QString::fromLatin1(x) + QLatin1Char('\n') + QString::fromLatin1(extra));
}
} // namespace

TEST(BranchConditionsvarSpecTest, EveryCompareOperatorOnABattlefieldCount)
{
    for (const char *compare : {"GE1", "GT0", "LE2", "LT3", "EQ0", "NE2"}) {
        EXPECT_TRUE(withCompare(compare, "Count$Valid Creature.YouCtrl").isEmpty()) << compare;
    }
}

TEST(BranchConditionsvarSpecTest, CompareOperandCanBeAnotherCount)
{
    EXPECT_TRUE(withCompare("GTY", "Count$Valid Creature.YouCtrl", "SVar:Y:Count$Valid Creature.OppCtrl").isEmpty());
    EXPECT_TRUE(withCompare("GEY", "Count$Valid Creature.YouCtrl", "SVar:Y:Number$3").isEmpty());
}

TEST(BranchConditionsvarSpecTest, DefaultCompareAndInlineCount)
{
    EXPECT_TRUE(
        reasonsFor(QStringLiteral("BranchConditionSVar$ X"), QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl"))
            .isEmpty());
    EXPECT_TRUE(reasonsFor(QStringLiteral("BranchConditionSVar$ Count$Valid Creature.YouCtrl"), {}).isEmpty());
}

TEST(BranchConditionsvarSpecTest, OtherCountFormsThatAlreadyWork)
{
    for (const char *x : {"Count$ValidGraveyard Card.YouOwn", "Count$YourLifeTotal", "Count$CardCounters.LORE",
                          "Count$Valid Card.Self+counters_GE1_P1P1", "Count$Valid Planeswalker.Jace+YouCtrl",
                          "Count$xPaid", "Count$TimesKicked", "Count$Domain"}) {
        EXPECT_TRUE(withCompare("GE2", x).isEmpty()) << x;
    }
}

TEST(BranchConditionsvarSpecTest, CompareWithoutAKnownOperatorStaysRefused)
{
    EXPECT_EQ(withCompare("ZZ3", "Count$Valid Creature.YouCtrl"),
              QStringList{QStringLiteral("param:Branch.BranchConditionSVarCompare:ZZ3")});
}

TEST(BranchConditionsvarSpecTest, MissingConditionStaysRefused)
{
    EXPECT_TRUE(reasonsFor(QStringLiteral("BranchConditionSVarCompare$ GE1"), {})
                    .contains(QStringLiteral("param:Branch.BranchConditionSVar:missing")));
}

TEST(BranchConditionsvarSpecTest, AnArmLinkMayCarryItsOwnGate)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ X | TrueSubAbility$ T\n"
        "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Count$Valid Land.YouCtrl\n"
        "SVar:T:DB$ GainLife | LifeAmount$ 2 | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].reasons.isEmpty()) << s.abilities[0].reasons.join(",").toStdString();
    // An arm gate the resolver can't read is still refused, as a plain link's would be.
    const QString bad =
        QString(text).replace(QStringLiteral("SVar:Y:Count$Valid Land.YouCtrl"), QStringLiteral("SVar:Y:Count$Bogus"));
    const FaceSupport b = checkSupport(CardScript::parse(bad).faces[0]);
    ASSERT_EQ(b.abilities.size(), 1);
    EXPECT_FALSE(b.abilities[0].reasons.isEmpty());
    EXPECT_FALSE(b.abilities[0].reasons.contains(QStringLiteral("param:Branch.nested-condition")));
}

TEST(BranchConditionsvarSpecTest, ASetStateArmWithItsOwnGateIsNotRefusedAsNestedCondition)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ Branch | Cost$ T | BranchConditionSVar$ X | TrueSubAbility$ T\n"
        "SVar:X:Count$Valid Card.Self+counters_GE4_CHARGE\nSVar:Y:Count$RememberedSize\n"
        "SVar:T:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ Y\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("param:Branch.nested-condition")));
}
