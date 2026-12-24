// t6-sel-numeric-var-a: cmc/power/toughness compared to X/Y/Z.
// The parser reads a stat test against an SVar behind allowX / allowY / allowNamedVar; these tests pin the callers
// that now pass the whole SVar scope (not only X) where the resolver reads the selector's own SVar.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? s.vetoReasons : s.abilities[0].reasons;
}
} // namespace

// The SVar scope the parsers receive: any of X, Y or a named SVar is read when the count parser knows its value.
TEST(T6SelNumericVarA, TheScopeNamesAnyReadableSVar)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("X"), QStringLiteral("Count$xPaid")},
        {QStringLiteral("Y"), QStringLiteral("Count$LifeYouLostThisTurn")},
        {QStringLiteral("Z"), QStringLiteral("Count$CardPower")},
        {QStringLiteral("W"), QStringLiteral("Count$CardCounters.VOID")},
    };
    for (const char *name : {"X", "Y", "Z", "W"}) {
        EXPECT_TRUE(CountExpr::parseAmount(QLatin1String(name), svars).isSupported()) << name;
    }
    // TriggeredCard$CardSumPT is the total power and toughness of the triggering card (Wild Pair).
    const QMap<QString, QString> sum = {{QStringLiteral("X"), QStringLiteral("TriggeredCard$CardSumPT")}};
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("X"), sum).isSupported());
}

// ChangeZoneAll's ChangeType$ passes the whole scope: the resolver reads the selector's own SVar, so a Y test runs.
TEST(T6SelNumericVarA, ChangeZoneAllChangeTypeReadsTheScope)
{
    const char *line = "A:SP$ ChangeZoneAll | ChangeType$ Creature.cmcLEY | Origin$ Battlefield | Destination$ Exile";
    EXPECT_TRUE(supported(line, "SVar:Y:Count$CardCounters.VOID"));
    EXPECT_FALSE(supported(line));
    EXPECT_TRUE(reasonsOf(line).contains(QStringLiteral("valid:cmcLEY")));
}

// Dig's ChangeValid$ passes the whole scope, not only X.
TEST(T6SelNumericVarA, DigChangeValidReadsTheScope)
{
    const char *line = "A:SP$ Dig | DigNum$ 6 | ChangeNum$ 2 | Optional$ True | ChangeValid$ Creature.cmcLEY | "
                       "SkipReorder$ True";
    EXPECT_TRUE(supported(line, "SVar:Y:Count$LifeYouLostThisTurn"));
    EXPECT_FALSE(supported(line));
    EXPECT_TRUE(reasonsOf(line).contains(QStringLiteral("valid:cmcLEY")));
}

// DigMultiple reads each comma-separated kind through the same scope.
TEST(T6SelNumericVarA, DigMultipleChangeValidReadsTheScope)
{
    const char *line = "A:SP$ DigMultiple | DigNum$ 6 | ChangeValid$ Creature.cmcLEY,Land | Optional$ True";
    EXPECT_TRUE(supported(line, "SVar:Y:Count$LifeYouLostThisTurn"));
    EXPECT_FALSE(supported(line));
}

// A trigger's ChangeType$ search reads X from the triggering card's total power and toughness (Wild Pair).
TEST(T6SelNumericVarA, TriggerSearchChangeTypeReadsTotalPT)
{
    const char *trigger = "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                          "Execute$ TrigChange";
    const char *defs = "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ "
                       "Creature.totalPT_EQX | ChangeNum$ 1\nSVar:X:TriggeredCard$CardSumPT";
    EXPECT_TRUE(supported(trigger, defs));
}

// ValidTgts$ keeps reading X where the target-time check evaluates it.
TEST(T6SelNumericVarA, ValidTgtsReadsX)
{
    EXPECT_TRUE(supported("A:AB$ Tap | Cost$ T | ValidTgts$ Creature.powerLEX", "SVar:X:Count$xPaid"));
    EXPECT_TRUE(supported("A:SP$ Destroy | ValidTgts$ Permanent.nonLand+cmcLEX+OppCtrl", "SVar:X:Count$xPaid"));
    EXPECT_FALSE(supported("A:AB$ Tap | Cost$ T | ValidTgts$ Creature.powerLEX"));
    // #2170 names the target parameter in the reason.
    EXPECT_TRUE(reasonsOf("A:AB$ Tap | Cost$ T | ValidTgts$ Creature.powerLEX")
                    .contains(QStringLiteral("valid:ValidTgts.powerLEX")));
}
