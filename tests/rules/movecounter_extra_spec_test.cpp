// W23-4 MoveCounter extras: TargetUnique$, RememberAmount$, omitted CounterNum$=1, Source$ Self with Defined$
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line, bool triggeredCard = false)
{
    TriggerScope scope;
    scope.hasTriggeredCard = triggeredCard;
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, scope);
}

bool faceSupported(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    return !s.vetoed && !s.abilities.isEmpty() && s.abilities[0].supported;
}
} // namespace

TEST(MovecounterExtraSpecTest, TargetUniqueOnTwoTargetsAndParentTarget)
{
    EXPECT_EQ(reasonsOf("SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TargetUnique$ True | "
                        "CounterType$ P1P1 | CounterNum$ 1"),
              QStringList{});
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | TargetUnique$ True | "
                        "CounterType$ P1P1 | CounterNum$ 1"),
              QStringList{});
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | TargetUnique$ False | "
                          "CounterType$ P1P1 | CounterNum$ 1")
                    .contains(QStringLiteral("param:MoveCounter.TargetUnique")));
    // TargetUnique is read for any link with ValidTgts$ (a single target satisfies it trivially); without one it
    // stays manual.
    EXPECT_FALSE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | TargetUnique$ True | "
                           "CounterType$ P1P1 | CounterNum$ 1")
                     .contains(QStringLiteral("param:MoveCounter.TargetUnique")));
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ Enchanted | TargetUnique$ True | "
                          "CounterType$ P1P1 | CounterNum$ 1")
                    .contains(QStringLiteral("param:MoveCounter.TargetUnique")));
}

TEST(MovecounterExtraSpecTest, RememberAmountBesideRememberPut)
{
    EXPECT_EQ(reasonsOf("AB$ MoveCounter | Cost$ T | Source$ Self | ValidTgts$ Creature | CounterType$ Any | "
                        "CounterNum$ Any | RememberAmount$ True"),
              QStringList{});
    EXPECT_EQ(reasonsOf("AB$ MoveCounter | Cost$ T | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | "
                        "CounterNum$ 1 | RememberAmount$ False"),
              QStringList{});
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | "
                          "CounterNum$ 1 | RememberAmount$ Yes")
                    .contains(QStringLiteral("param:MoveCounter.RememberAmount")));
    EXPECT_TRUE(faceSupported(
        QStringLiteral("Name:Test Remember\nManaCost:2\nTypes:Artifact\n"
                       "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | "
                       "CounterNum$ Any | RememberAmount$ True | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X\n"
                       "SVar:X:Remembered$Amount\n")));
}

TEST(MovecounterExtraSpecTest, OmittedCounterNumDefaultsToOne)
{
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | CounterType$ Any"),
              QStringList{});
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ ")
                    .contains(QStringLiteral("expr:MoveCounter.CounterNum")));
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ All")
                    .contains(QStringLiteral("counter:MoveCounter.type")));
}

TEST(MovecounterExtraSpecTest, SourceSelfWithDefinedPermanent)
{
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | CounterType$ Any", true),
              QStringList{});
    EXPECT_EQ(
        reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCard | CounterType$ LOYALTY | CounterNum$ 2",
                  true),
        QStringList{});
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | CounterType$ Any", false)
                    .contains(QStringLiteral("defined:MoveCounter.TriggeredCardLKICopy")));
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ Enchanted | CounterType$ P1P1"), QStringList{});

    EXPECT_TRUE(faceSupported(
        QStringLiteral("Name:Test Beacon\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                       "TriggerZones$ Battlefield | Execute$ TrigMove\n"
                       "SVar:TrigMove:DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | "
                       "CounterType$ Any\n")));
    EXPECT_TRUE(faceSupported(
        QStringLiteral("Name:Test Transfer\nManaCost:1 U\nTypes:Artifact\n"
                       "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBMove\n"
                       "SVar:DBMove:DB$ MoveCounter | Source$ Self | Defined$ Targeted | CounterType$ P1P1\n")));
    EXPECT_TRUE(faceSupported(
        QStringLiteral("Name:Test Remembered Receiver\nManaCost:1 G\nTypes:Artifact\n"
                       "A:AB$ PutCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
                       "RememberCards$ True | SubAbility$ DBMove\n"
                       "SVar:DBMove:DB$ MoveCounter | Source$ Self | Defined$ Remembered | CounterType$ P1P1\n")));

    EXPECT_FALSE(faceSupported(
        QStringLiteral("Name:Test Missing Target\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | Defined$ Targeted | CounterType$ P1P1\n")));
    EXPECT_FALSE(faceSupported(
        QStringLiteral("Name:Test Missing Producer\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | Defined$ Remembered | CounterType$ P1P1\n")));
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ Self | CounterType$ P1P1")
                    .contains(QStringLiteral("targets:MoveCounter")));
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ Valid Creature | CounterType$ P1P1")
                    .contains(QStringLiteral("defined:MoveCounter.Valid Creature")));
    EXPECT_FALSE(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | ValidTgts$ Creature | "
                           "CounterType$ P1P1",
                           true)
                     .isEmpty());
}
