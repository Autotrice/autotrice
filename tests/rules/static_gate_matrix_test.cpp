// Made-up Forge-syntax static lines: which gated Continuous lines the support check accepts.
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList refused(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    face.statics.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return checkSupport(face).vetoReasons;
}
} // namespace

TEST(StaticGateMatrix, EveryGateReadsOnTheLayersTheServerRuns)
{
    const char *gates[] = {"Condition$ Threshold",
                           "CheckSVar$ Count$Valid Creature.YouCtrl | SVarCompare$ GE3",
                           "IsPresent$ Creature.Other+YouCtrl | PresentCompare$ GE2",
                           "IsPresent$ Creature.OppCtrl | PresentZone$ Battlefield | PresentCompare$ EQ0",
                           "IsPresent$ Card.YouOwn | PresentZone$ Graveyard | PresentCompare$ GE4",
                           "IsPresent$ Card | PresentZone$ Hand | PresentPlayer$ You | PresentCompare$ LE1",
                           "IsPresent$ Creature | PresentPlayer$ Opponent | PresentCompare$ GE1",
                           "CheckSVar$ X | SVarCompare$ GE1",
                           "CheckSVar$ X | SVarCompare$ GE1 | CheckSecondSVar$ X | SecondSVarCompare$ LE5",
                           "IsPresent$ Creature | PresentPlayer$ Opponent | IsPresent2$ Land.YouCtrl | "
                           "PresentCompare2$ GE2",
                           // Storied: provable from the board (3+ artifacts/legendaries/Sagas); else Unknown.
                           "Condition$ EnduringStory"};
    const char *layers[] = {"Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | AddToughness$ 2",
                            "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Trample",
                            "Mode$ Continuous | AffectedDefined$ Self | SetPower$ 5 | SetToughness$ 5",
                            "Mode$ Continuous | AffectedDefined$ Self | AddType$ Artifact",
                            "Mode$ Continuous | AffectedDefined$ Self | AddAbility$ Pi",
                            "Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ Tr"};
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"},
                                       {"Pi", "AB$ Mana | Cost$ T | Produced$ G"},
                                       {"Tr", "Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | "
                                              "Execute$ Dr"},
                                       {"Dr", "DB$ Draw | NumCards$ 1"}};
    for (const char *layer : layers) {
        for (const char *gate : gates) {
            const QString line = QString::fromLatin1(layer) + " | " + gate;
            EXPECT_EQ(refused(line.toLatin1().constData(), svars), QStringList()) << line.toStdString();
        }
    }
}

TEST(StaticGateMatrix, UnreadableGatesStayManual)
{
    const char *layer = "Mode$ Continuous | AffectedDefined$ Self | AddAbility$ Pi | ";
    const QMap<QString, QString> svars{{"Pi", "AB$ Mana | Cost$ T | Produced$ G"}};
    // A condition the server cannot measure, a compare against an SVar that is not there, a player word it does not know.
    for (const char *gate : {"Condition$ NotARealCondition", "IsPresent$ Creature | PresentCompare$ GTY",
                             "IsPresent$ Creature | PresentPlayer$ Each", "CheckSVar$ Count$Nonsense | SVarCompare$ GE1"}) {
        EXPECT_FALSE(refused((QString::fromLatin1(layer) + gate).toLatin1().constData(), svars).isEmpty()) << gate;
    }
}
