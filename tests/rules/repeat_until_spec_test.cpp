// RP1: Repeat-until over flat passes, measured at plan time (23 cards): RP1: Repeat-until over flat passes, measured at
// plan time (23 cards) Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(RepeatUntilSpecTest, LiveCountNoPassWritesIsSupported)
{
    EXPECT_TRUE(supported("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                          "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                          "SVar:Z:Count$Valid Creature.YouCtrl\n"));
}

TEST(RepeatUntilSpecTest, LiveCountThePassWritesIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBDraw | RepeatCheckSVar$ Z | RepeatSVarCompare$ LT7",
                                    "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                                    "SVar:Z:Count$InYourHand\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:after-pass"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, UnreadableCheckIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z",
                                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                                    "SVar:Z:Count$SomethingNew\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:unreadable"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, SVarCheckWithPresentIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatPresent$ Land",
                                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                                    "SVar:Z:Count$Valid Creature.YouCtrl\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:both"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, MaxRepeatMissingStaysRefusedWithoutStopParam)
{
    EXPECT_FALSE(
        supported("Repeat | RepeatSubAbility$ DBLose", "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"));
}

TEST(RepeatUntilSpecTest, MaxRepeatWithStopParamStillSupported)
{
    EXPECT_TRUE(
        supported("Repeat | RepeatSubAbility$ DBLose | MaxRepeat$ 3 | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                  "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                  "SVar:Z:Count$Valid Creature.YouCtrl\n"));
}

TEST(RepeatUntilSpecTest, RepeatOptionalStaysRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatOptional$ True | MaxRepeat$ 2",
                                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
    EXPECT_FALSE(r.isEmpty());
}

TEST(RepeatUntilSpecTest, OtherRepeatDefinedIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatDefined$ Targeted | RepeatPresent$ Card",
                                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:defined"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, RepeatPresentOnBattlefieldIsSupported)
{
    EXPECT_TRUE(
        supported("Repeat | RepeatSubAbility$ DBLose | MaxRepeat$ 2 | RepeatPresent$ Land.YouCtrl | RepeatCompare$ GE8",
                  "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"));
}

TEST(RepeatUntilSpecTest, RememberedSetCheckWithDigProducerIsSupported)
{
    EXPECT_TRUE(
        supported("Repeat | RepeatSubAbility$ DBClean | RepeatDefined$ Remembered | RepeatPresent$ Card | "
                  "RepeatSVarCompare$ EQ1",
                  "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
                  "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | "
                  "RememberChanged$ True | Reveal$ True\n"));
}

TEST(RepeatUntilSpecTest, HiddenRememberedCheckIsRefused)
{
    const QStringList r =
        reasonsOf("Repeat | RepeatSubAbility$ DBDig | RepeatDefined$ Remembered | RepeatPresent$ Card",
                  "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand | "
                  "RememberChanged$ True\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check-hidden"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, SplicingApiInThePassIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBFlip | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                                    "SVar:DBFlip:DB$ FlipCoin | Defined$ You\nSVar:Z:Count$Valid Creature.YouCtrl\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:until.spliced-pass"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, UnknownRememberProducerIsRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBA | RepeatDefined$ Remembered | RepeatPresent$ Card",
                                    "SVar:DBA:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True\n");
    EXPECT_FALSE(r.isEmpty());
}

TEST(RepeatUntilSpecTest, MathSuffixOnALiveCountIsRead)
{
    EXPECT_TRUE(supported("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                          "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                          "SVar:Z:Count$Valid Creature.YouCtrl/HalfUp\n"));
}

TEST(RepeatUntilSpecTest, MathSuffixDoesNotHideWhatTheCountReads)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBDraw | RepeatCheckSVar$ Z | RepeatSVarCompare$ LT7",
                                    "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                                    "SVar:Z:Count$InYourHand/HalfUp\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:after-pass"))) << r.join(',').toStdString();
}

TEST(RepeatUntilSpecTest, RememberedSetCheckWithAChangeZoneAllProducerIsSupported)
{
    EXPECT_TRUE(supported(
        "Repeat | RepeatSubAbility$ DBMove | RepeatDefined$ Remembered | RepeatPresent$ Card | RepeatCompare$ EQ1",
        "SVar:DBMove:DB$ ChangeZoneAll | ChangeType$ Creature.YouCtrl | Origin$ Battlefield | Destination$ Exile | "
        "RememberChanged$ True\n"));
}

TEST(RepeatUntilSpecTest, RememberedSelectorComparingToRememberedIsRefusedAtPlanTime)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                                    "SVar:Z:Remembered$Valid Card.sharesCardTypeWithOther Remembered\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:set-shape"))) << r.join(',').toStdString();
}
