// t6-repeat-until-loop: Repeat (until) second pass. A stop condition is measured at its marker, after the pass ran,
// so it may read what the pass writes; counts of any zone are read; and the planned set of a pass is followed into
// the per-player chain a RepeatEach runs.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

bool supported(const char *ability, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

const QString kLosePass = QStringLiteral("SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
} // namespace

TEST(T6RepeatUntilLoop, AStopCheckReadsWhatThePassWrites)
{
    // Suntail Squadron: conjure a card into hand until the hand has seven. The hand size is measured after the pass.
    const char *ability = "Repeat | RepeatSubAbility$ DBConjure | RepeatCheckSVar$ X | RepeatSVarCompare$ LT7";
    const QString extra = QStringLiteral("SVar:DBConjure:DB$ MakeCard | Conjure$ True | Name$ Test Bear | Zone$ Hand\n"
                                         "SVar:X:Count$ValidHand Card.YouOwn\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ADrawPassDrivesAHandSizeCheck)
{
    const char *ability = "Repeat | RepeatSubAbility$ DBDraw | RepeatCheckSVar$ Z | RepeatSVarCompare$ LT7";
    const QString extra = QStringLiteral("SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                                         "SVar:Z:Count$InYourHand\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ACompositeCheckReadsAWrittenTerm)
{
    const char *ability = "Repeat | RepeatSubAbility$ DBDraw | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1";
    const QString extra = QStringLiteral("SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                                         "SVar:Z:SVar$H/Plus.1\nSVar:H:Count$InYourHand\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ARepeatPresentCheckReadsWhatThePassChanges)
{
    const char *ability = "Repeat | RepeatSubAbility$ DBMove | MaxRepeat$ 2 | RepeatPresent$ Land.YouCtrl | "
                          "RepeatCompare$ GE8";
    const QString extra = QStringLiteral(
        "SVar:DBMove:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Land | ChangeNum$ 1\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AnyZoneCountIsRead)
{
    // A count of another zone is a fact like the battlefield's: a pass that doesn't touch it leaves it stable.
    const char *ability =
        "Repeat | RepeatSubAbility$ DBLose | MaxRepeat$ 2 | RepeatCheckSVar$ X | RepeatSVarCompare$ GE1";
    const QString extra = kLosePass + QStringLiteral("SVar:X:Count$ValidGraveyard Card.YouOwn\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AnUnknownCountStaysRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ X",
                                    kLosePass + QStringLiteral("SVar:X:Count$SomethingNew\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:unreadable"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ARepeatEachPassesPlannedSetIsFollowed)
{
    // Eureka: each player may put a permanent onto the battlefield, imprinted; repeat while any was put.
    const char *ability = "Repeat | RepeatSubAbility$ DBForget | RepeatCheckSVar$ PutCount | SubAbility$ DBCleanup";
    const QString extra =
        QStringLiteral("SVar:DBForget:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBRepeatChoice\n"
                       "SVar:DBRepeatChoice:DB$ RepeatEach | StartingWith$ You | RepeatSubAbility$ DBChoose | "
                       "RepeatPlayers$ Player\n"
                       "SVar:DBChoose:DB$ ChangeZone | DefinedPlayer$ Player.IsRemembered | Origin$ Hand | "
                       "Destination$ Battlefield | ChangeType$ Permanent | ChangeNum$ 1 | Imprint$ True\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"
                       "SVar:PutCount:Count$Valid Card.IsImprinted\n");
    const QStringList r = reasonsOf(ability, extra);
    EXPECT_FALSE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ARepeatEachPassInAnotherZoneStaysRefused)
{
    // The same pass, but the imprinted card stays in hand while the check counts exile: the planned set never
    // reaches the counted zone.
    const char *ability = "Repeat | RepeatSubAbility$ DBForget | RepeatCheckSVar$ PutCount | SubAbility$ DBCleanup";
    const QString extra =
        QStringLiteral("SVar:DBForget:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBRepeatChoice\n"
                       "SVar:DBRepeatChoice:DB$ RepeatEach | StartingWith$ You | RepeatSubAbility$ DBChoose | "
                       "RepeatPlayers$ Player\n"
                       "SVar:DBChoose:DB$ ChangeZone | DefinedPlayer$ Player.IsRemembered | Origin$ Hand | "
                       "Destination$ Hand | ChangeType$ Permanent | ChangeNum$ 1 | Imprint$ True\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"
                       "SVar:PutCount:Count$ValidExile Card.IsImprinted\n");
    const QStringList r = reasonsOf(ability, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}
