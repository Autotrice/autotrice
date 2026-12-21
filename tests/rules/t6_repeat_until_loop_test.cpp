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

/// The SVar lines of a Repeat pass: the links are DB0, DB1, ... chained by SubAbility$.
QString passLinks(const QStringList &links)
{
    QString out;
    for (qsizetype i = 0; i < links.size(); ++i) {
        QString body = links.at(i);
        if (i + 1 < links.size()) {
            body += QStringLiteral(" | SubAbility$ DB%1").arg(i + 1);
        }
        out += QStringLiteral("SVar:DB%1:%2\n").arg(i).arg(body);
    }
    return out;
}

/// A Repeat whose check reads SVar X, so a test can pin where the pass plans the Remembered set.
const char *kSetRepeat = "Repeat | RepeatSubAbility$ DB0 | RepeatCheckSVar$ X | RepeatSVarCompare$ GE1";
const QString kClearRemembered = QStringLiteral("DB$ Cleanup | ClearRemembered$ True");
const QString kRememberExile = QStringLiteral(
    "DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True");
const QString kCountExile = QStringLiteral("SVar:X:Count$ValidExile Card.IsRemembered\n");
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

TEST(T6RepeatUntilLoop, AFalseRememberKeyDoesNotMoveTheSet)
{
    // RememberChanged$ False remembers nothing: the exile set the first link plans is what the check counts.
    const QString extra =
        passLinks({kClearRemembered, kRememberExile,
                   QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                                  "ChangeNum$ 1 | RememberChanged$ False")}) +
        kCountExile;
    EXPECT_TRUE(supported(kSetRepeat, extra)) << reasonsOf(kSetRepeat, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AFalseRememberKeyLeavesTheSetEmpty)
{
    // The only remembering link says False: nothing is planned, so its destination is not read as the set's zone.
    const QString extra =
        passLinks(
            {kClearRemembered, QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                                              "ChangeNum$ 1 | RememberChanged$ False")}) +
        kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AForgetOtherRememberedStartsTheSetOver)
{
    // Only the cards the forgetful link remembers stay: the battlefield set is what the check counts, not exile's.
    const QString extra =
        passLinks({kClearRemembered, kRememberExile,
                   QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                                  "ChangeNum$ 1 | RememberChanged$ True | ForgetOtherRemembered$ True")}) +
        QStringLiteral("SVar:X:Count$Valid Card.IsRemembered\n");
    EXPECT_TRUE(supported(kSetRepeat, extra)) << reasonsOf(kSetRepeat, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AForgetOtherRememberedDropsTheEarlierZone)
{
    // Defined$ Remembered moves the set on but remembers nothing: after the forget the set is empty, not exile.
    const QString extra = passLinks({kClearRemembered, kRememberExile,
                                     QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Battlefield | ForgetOtherRemembered$ True")}) +
                          kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AForgetChangedStartsTheSetOverForLaterLinks)
{
    // The exile cards are remembered and then dropped by the forget: the later exile set is the whole set.
    const QString extra =
        passLinks({kClearRemembered, kRememberExile,
                   QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                                  "ChangeNum$ 1 | RememberChanged$ True | ForgetChanged$ True"),
                   kRememberExile}) +
        kCountExile;
    EXPECT_TRUE(supported(kSetRepeat, extra)) << reasonsOf(kSetRepeat, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, AForgetChangedDropsTheSet)
{
    // Nothing remembers after the forget: the exile zone remembered before it can't be counted.
    const QString extra =
        passLinks({kClearRemembered, kRememberExile,
                   QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | "
                                  "ForgetChanged$ True")}) +
        kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ARememberWithNoDestinationMakesTheSetMixed)
{
    // A Dig remembers the picked cards but names no destination: the exile zone known so far can't be kept.
    const QString extra =
        passLinks({kClearRemembered, kRememberExile,
                   QStringLiteral("DB$ Dig | DigNum$ 1 | ChangeNum$ 1 | ChangeValid$ Card | RememberChanged$ True")}) +
        kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ANonRememberingLinkWithNoDestinationKeepsTheSet)
{
    // Only a link that remembers poisons the set: a Dig that remembers nothing leaves the exile set alone.
    const QString extra = passLinks({kClearRemembered, kRememberExile,
                                     QStringLiteral("DB$ Dig | DigNum$ 1 | ChangeNum$ 1 | ChangeValid$ Card")}) +
                          kCountExile;
    EXPECT_TRUE(supported(kSetRepeat, extra)) << reasonsOf(kSetRepeat, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ADigSecondDestinationIsRead)
{
    // Both the picked and the rest cards go to hand: DestinationZone2$ names a single zone, so it is read.
    const QString extra =
        passLinks({kClearRemembered, QStringLiteral("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeValid$ Card | "
                                                    "DestinationZone2$ Hand | RememberChanged$ True")}) +
        QStringLiteral("SVar:X:Count$ValidHand Card.IsRemembered\n");
    EXPECT_TRUE(supported(kSetRepeat, extra)) << reasonsOf(kSetRepeat, extra).join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ADigSplitBetweenTwoDestinationsIsMixed)
{
    // The picked cards go to exile and the rest to the graveyard: the remembered set is split, not all in exile.
    const QString extra =
        passLinks({kClearRemembered,
                   QStringLiteral("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeValid$ Card | DestinationZone$ Exile | "
                                  "DestinationZone2$ Graveyard | RememberChanged$ True")}) +
        kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(T6RepeatUntilLoop, ADigSecondDestinationListIsMixed)
{
    // A list of destinations stays mixed even when the first entry is the zone remembered so far.
    const QString extra = passLinks({kClearRemembered, kRememberExile,
                                     QStringLiteral("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | ChangeValid$ Card | "
                                                    "DestinationZone2$ Exile,Graveyard | RememberChanged$ True")}) +
                          kCountExile;
    const QStringList r = reasonsOf(kSetRepeat, extra);
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}
