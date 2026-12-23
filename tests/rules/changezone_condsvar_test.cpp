// CHANGEZONE-CONDSVAR: a ChangeZone link carries the resolver's generic ConditionCheckSVar$ gate (REG-COND-SVAR rules).
// Scripts below are made up in Forge's shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static QStringList reasonsOf(const char *text)
{
    const CardScript script = CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const AbilitySupport &a : checkSupport(script.faces.value(0)).abilities) {
        all.append(a.reasons);
    }
    return all;
}

TEST(ChangeZoneCondSVar, TriggeredMoveWithGateIsSupported)
{
    const QStringList r =
        reasonsOf("Name:Test Gate\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
                  "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "Execute$ TrigMove\n"
                  "SVar:TrigMove:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                  "ValidTgts$ Creature.YouOwn | ConditionCheckSVar$ X | ConditionSVarCompare$ LT7\n"
                  "SVar:X:Count$LifeYouGainedThisTurn\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(ChangeZoneCondSVar, KickerCountGateOnSecondSearchIsSupported)
{
    const QStringList r = reasonsOf("Name:Test Kick\nManaCost:2\nTypes:Sorcery\nK:Kicker:2\n"
                                    "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | "
                                    "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBMore\n"
                                    "SVar:DBMore:DB$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                    "ChangeType$ Land.Basic | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1\n"
                                    "SVar:X:Count$TimesKicked\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(ChangeZoneCondSVar, OptionalWithGateIsReadOnTheFirstLink)
{
    // #2723: nothing before the link can change the count, so the "may" can be asked beside the gate.
    const QStringList r =
        reasonsOf("Name:Test Opt\nManaCost:2\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land | "
                  "Optional$ True | ConditionCheckSVar$ X\nSVar:X:Count$ValidBattlefield Land.YouCtrl\n");
    EXPECT_FALSE(r.contains(QStringLiteral("condition:Optional"))) << r.join(',').toStdString();
}

TEST(ChangeZoneCondSVar, OptionalWithAGateThatCannotBeReadAgainStaysManual)
{
    // The first search changes the count, and the ungated draw after the second keeps its gate from being read again
    // when the step runs.
    const QStringList r =
        reasonsOf("Name:Test Opt\nManaCost:2\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | "
                  "SubAbility$ DBMore\n"
                  "SVar:DBMore:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land | "
                  "Optional$ True | ConditionCheckSVar$ X | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"
                  "SVar:X:Count$ValidBattlefield Land.YouCtrl\n");
    EXPECT_TRUE(r.contains(QStringLiteral("condition:Optional"))) << r.join(',').toStdString();
}

TEST(ChangeZoneCondSVar, SelfMoveAcceptsMandatory)
{
    const QStringList r = reasonsOf("Name:Test Mand\nManaCost:2\nTypes:Sorcery\n"
                                    "A:SP$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand | "
                                    "Mandatory$ True\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(ChangeZoneCondSVar, ActivatedMoveWithGateStaysManual)
{
    // #2218: the link resolver measures an activated ChangeZone's gate before the move, so a readable gate is
    // supported.
    const QStringList r = reasonsOf("Name:Test Act\nManaCost:2\nTypes:Artifact\n"
                                    "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Hand | "
                                    "ValidTgts$ Creature.YouOwn | ConditionCheckSVar$ X | ConditionSVarCompare$ LT7\n"
                                    "SVar:X:Count$LifeYouGainedThisTurn\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
    // A gate whose count the server can't read keeps the activated move manual.
    const QStringList unread = reasonsOf("Name:Test Act\nManaCost:2\nTypes:Artifact\n"
                                         "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Hand | "
                                         "ValidTgts$ Creature.YouOwn | ConditionCheckSVar$ X | "
                                         "ConditionSVarCompare$ LT7\n"
                                         "SVar:X:Count$Intensity\n");
    EXPECT_FALSE(unread.isEmpty());
}
