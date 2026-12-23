// t8-190: X binding in power and toughness tests. A count selector that compares a card's power or toughness
// against an SVar (`Creature.powerLEY`, `Creature.toughnessLTX`) is readable when the count that names it can read
// the SVar, and the value is bound when the count is evaluated (never at parse time). Scripts are made-up cards
// shaped like the Forge ones; the CardFacts are built by hand.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QString face(const QString &ability, const QString &extra = {})
{
    return QStringLiteral("Name:Test Card\nManaCost:1\nTypes:Instant\nA:") + ability + QLatin1Char('\n') + extra;
}

QStringList reasonsFor(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    out.removeDuplicates();
    return out;
}

std::optional<int> eval(const char *amount, const QMap<QString, QString> &svars, const BoardView &board = {})
{
    const CountExpr expr = CountExpr::parseAmount(QString::fromUtf8(amount), svars);
    if (!expr.isSupported()) {
        return std::nullopt;
    }
    return expr.evaluate(board);
}

CardFacts creature(int power, int toughness = 1, const QStringList &extraTypes = {})
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = QStringList{QStringLiteral("Creature")} + extraTypes;
    facts.powerKnown = true;
    facts.power = power;
    facts.toughness = toughness;
    return facts;
}

// The targeted-card count of Unified Strike / Sage-Eye Avengers / Welcome to the Fold: the target's power or
// toughness is compared with the named SVar while the condition is read.
const char *kTargeted = "SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | "
                        "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1";
} // namespace

// Unified Strike: `SVar:X:Targeted$Valid Creature.powerLEY` with `SVar:Y:Count$Valid Soldier`.
TEST(T8_190XBindingPowerToughness, TargetedValidReadsTheNamedSVar)
{
    const QStringList reasons = reasonsFor(
        face(kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLEY\nSVar:Y:Count$Valid Soldier")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Sage-Eye Avengers: the variable is the source's own power.
TEST(T8_190XBindingPowerToughness, TargetedValidReadsSourcePower)
{
    const QStringList reasons =
        reasonsFor(face(kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLTY\nSVar:Y:Count$CardPower")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLTY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Exert Influence: the variable is the number of colours of mana spent.
TEST(T8_190XBindingPowerToughness, TargetedValidReadsConverge)
{
    const QStringList reasons =
        reasonsFor(face(kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLEY\nSVar:Y:Count$Converge")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Nimbus Champion: the variable counts the Warriors the whole team controls.
TEST(T8_190XBindingPowerToughness, TargetedValidReadsTeamCount)
{
    const QStringList reasons = reasonsFor(face(
        kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLEY\nSVar:Y:Count$Valid Warrior.YourTeamCtrl")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Welcome to the Fold: toughness against the madness-aware count. The condition names Z, Z names Y, and Y is
// `Count$Madness.X.2` over the paid X.
TEST(T8_190XBindingPowerToughness, TargetedValidReadsMadnessCount)
{
    const QStringList reasons = reasonsFor(face(
        QStringLiteral("SP$ GainControl | ValidTgts$ Creature | ConditionCheckSVar$ Z | ConditionSVarCompare$ EQ1"),
        QStringLiteral("SVar:Z:Targeted$Valid Creature.toughnessLEY\nSVar:Y:Count$Madness.X.2\n"
                       "SVar:X:Count$xPaid")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:toughnessLEY")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// No SVar of that name: the selector still names the missing value, so the card stays manual.
TEST(T8_190XBindingPowerToughness, TargetedValidWithoutTheSVarStaysManual)
{
    const QStringList reasons = reasonsFor(face(kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLEY")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// The SVar exists but cannot be read: accepting the test would only rename the problem.
TEST(T8_190XBindingPowerToughness, TargetedValidWithUnreadableSVarStaysManual)
{
    const QStringList reasons = reasonsFor(
        face(kTargeted, QStringLiteral("SVar:X:Targeted$Valid Creature.powerLEY\nSVar:Y:Count$NoSuchThing")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// The value is bound when the count is evaluated: the target's power against the number of Soldiers, not a
// hardcoded X.
TEST(T8_190XBindingPowerToughness, TargetedValidBindsTheSVarWhenEvaluated)
{
    BoardView board;
    const QStringList soldier = {QStringLiteral("Soldier")};
    board.battlefield = {creature(1, 1, soldier), creature(1, 1, soldier), creature(1, 1, soldier)};
    board.targetedCard = creature(3);
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Targeted$Valid Creature.powerLEY")},
                                          {QStringLiteral("Y"), QStringLiteral("Count$Valid Soldier")}};
    EXPECT_EQ(eval("X", svars, board), 1); // power 3 <= 3 soldiers
    board.targetedCard = creature(4);
    EXPECT_EQ(eval("X", svars, board), 0); // power 4 > 3 soldiers
    board.battlefield.removeLast();
    board.targetedCard = creature(3);
    EXPECT_EQ(eval("X", svars, board), 0); // power 3 > 2 soldiers
}

// An unknown value stays unknown: no match, no offer, never a guess of 0.
TEST(T8_190XBindingPowerToughness, TargetedValidUnknownValueIsUnknown)
{
    BoardView board;
    board.battlefield = {creature(1, 1, {QStringLiteral("Soldier")})};
    CardFacts unknownPower;
    unknownPower.typesKnown = true;
    unknownPower.types = {QStringLiteral("Creature")};
    board.targetedCard = unknownPower;
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Targeted$Valid Creature.powerLEY")},
                                          {QStringLiteral("Y"), QStringLiteral("Count$Valid Soldier")}};
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
}

// Hulkling, Burgeoning Bruiser names two different variables in one selector (power against Y or toughness
// against Z). One bound value cannot answer both alternatives, so it stays manual.
TEST(T8_190XBindingPowerToughness, TwoVariablesInOneSelectorStayManual)
{
    const QMap<QString, QString> svars = {{QStringLiteral("Y"), QStringLiteral("Count$CardPower")},
                                          {QStringLiteral("Z"), QStringLiteral("Count$CardToughness")}};
    const ValidSelector selector =
        ValidSelector::parseWithSVars(QStringLiteral("Creature.powerGTY,Creature.toughnessGTZ"), &svars);
    EXPECT_FALSE(selector.isSupported());
    EXPECT_TRUE(selector.unsupported.contains(QStringLiteral("toughnessGTZ")))
        << selector.unsupported.join(QLatin1Char(',')).toStdString();
}

// Grenzo, Dungeon Warden: `ConditionPresent$ Card.Creature+powerLEY` with `Y: Count$CardPower`. The link gate
// reads Y and the count is the source's own power, which stays the same after the earlier library move, so the
// stat test is no longer the blocker (Grenzo stays manual for its ChangeZone from the library, outside this
// slice).
TEST(T8_190XBindingPowerToughness, GrenzoConditionPresentReadsY)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Name:Test Grenzo\nManaCost:X B R\nTypes:Legendary Creature Goblin Rogue\nPT:2/2\n"
                                  "A:AB$ ChangeZone | Cost$ 2 | Defined$ BottomOfLibrary | Origin$ Library | "
                                  "Destination$ Graveyard | RememberChanged$ True | SubAbility$ DBChangeZone\n"
                                  "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ All | "
                                  "Destination$ Battlefield | Hidden$ True | ConditionDefined$ Remembered | "
                                  "ConditionPresent$ Card.Creature+powerLEY | ConditionCompare$ GE1\n"
                                  "SVar:Y:Count$CardPower\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLEY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// The source's own power is a stable count across a plain card move, and unstable after a pump or a counter.
TEST(T8_190XBindingPowerToughness, SourcePowerIsStableOnlyAcrossMoves)
{
    linkfacts::Writes move;
    move.add(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Graveyard")));
    EXPECT_TRUE(LinkGate::xStableAfter(QStringLiteral("Count$CardPower"), true, move));
    linkfacts::Writes pump;
    pump.add(ScriptAbility::parse(QStringLiteral("DB$ Pump | Defined$ Self | NumAtt$ +1")));
    EXPECT_FALSE(LinkGate::xStableAfter(QStringLiteral("Count$CardPower"), true, pump));
    linkfacts::Writes counter;
    counter.add(
        ScriptAbility::parse(QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1")));
    EXPECT_FALSE(LinkGate::xStableAfter(QStringLiteral("Count$CardPower"), true, counter));
}

// Custodi Peacekeeper reads a draft note the server has no record of, so its ValidTgts$ stays manual.
TEST(T8_190XBindingPowerToughness, DraftNotesCountStaysManual)
{
    const QStringList reasons = reasonsFor(face(QStringLiteral("SP$ Tap | Cost$ T | ValidTgts$ Creature.powerLEX"),
                                                QStringLiteral("SVar:X:Count$DraftNotesHighest.Custodi Peacekeeper")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:ValidTgts.powerLEX")))
        << reasons.join(QLatin1Char(',')).toStdString();
}
