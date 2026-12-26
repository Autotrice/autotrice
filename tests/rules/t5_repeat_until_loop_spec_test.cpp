// t5a-repeat-until-loop: Repeat (until) loops: spliced-pass, check shapes, MaxRepeat, RepeatOptional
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

TEST(RepeatUntilLoopSpec, LiteralNumberWrapperIsRead)
{
    // Forge writes a literal SVar as `Number$ 1` (with a space); it is a value, not an unreadable count.
    const char *ability = "Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1";
    const QString extra = kLosePass + QStringLiteral("SVar:Z:Number$ 1\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, CompositeSVarExpressionReadsItsTerms)
{
    const char *ability = "Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1";
    const QString extra = kLosePass + QStringLiteral("SVar:Z:SVar$W/LimitMin.L\n"
                                                     "SVar:W:Count$Valid Creature.YouCtrl\n"
                                                     "SVar:L:Count$Valid Land.YouCtrl\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, CompositeSVarExpressionReadsAWrittenTermAfterThePass)
{
    // One term counts your hand, which the pass draws into: the marker measures the whole expression after the pass.
    const char *ability = "Repeat | RepeatSubAbility$ DBDraw | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1";
    const QString extra = QStringLiteral("SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                                         "SVar:Z:SVar$H/Plus.1\nSVar:H:Count$InYourHand\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RememberedSizeIsAPlannedSetOperand)
{
    // Scalpelexis: compare how many different names were remembered with how many cards were.
    const char *ability = "Repeat | RepeatSubAbility$ DBDig | RepeatCheckSVar$ X | RepeatSVarCompare$ LTY";
    const QString extra = QStringLiteral("SVar:DBDig:DB$ Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | "
                                         "RememberChanged$ True\n"
                                         "SVar:X:Remembered$DifferentCardNames\nSVar:Y:Count$RememberedSize\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, PlannedSetReachingTheCountedZoneIsRead)
{
    // Rally the Horde: the imprinted card is exiled, and the check counts imprinted lands in exile.
    const char *ability = "Repeat | RepeatSubAbility$ DBClean | RepeatCheckSVar$ X | RepeatSVarCompare$ EQ0";
    const QString extra = QStringLiteral("SVar:DBClean:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBDig\n"
                                         "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                                         "Imprint$ True\n"
                                         "SVar:X:Count$ValidExile Land.IsImprinted\n");
    EXPECT_TRUE(supported(ability, extra)) << reasonsOf(ability, extra).join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, PlannedSetInAnotherZoneStaysRefused)
{
    // The same check when the imprinted card goes to hand: it hasn't reached exile while the pass is planned.
    const QStringList r =
        reasonsOf("Repeat | RepeatSubAbility$ DBClean | RepeatCheckSVar$ X | RepeatSVarCompare$ EQ0",
                  QStringLiteral("SVar:DBClean:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBDig\n"
                                 "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand | "
                                 "Imprint$ True\n"
                                 "SVar:X:Count$ValidExile Land.IsImprinted\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:check:zone-set"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, SplicedPassStaysRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBFlip | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1",
                                    "SVar:DBFlip:DB$ Clash | Defined$ You\nSVar:Z:Count$Valid Creature.YouCtrl\n");
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:until.spliced-pass"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalWithoutAStopIsSupported)
{
    // T8-514: a pass, then a yes/no question between passes; MaxRepeat caps how many passes are offered.
    const QStringList r =
        reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatOptional$ True | MaxRepeat$ 2", kLosePass);
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalDeciderStaysRefused)
{
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatOptional$ True | MaxRepeat$ 2 | "
                                    "RepeatOptionalDecider$ You",
                                    kLosePass);
    EXPECT_TRUE(r.contains(QStringLiteral("param:Repeat.RepeatOptionalDecider"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalNeedsAPassTheResolverCanPauseAfter)
{
    // #2900: "again?" is asked on what the pass did. A pass with a Clash can't be run and paused after (a coin, die
    // or choice pass is expanded late instead, t8-818d).
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBClash | RepeatOptional$ True",
                                    QStringLiteral("SVar:DBClash:DB$ Clash | Defined$ You\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:optional-pass:Clash"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalInsideAChoiceIsAskedBetweenPasses)
{
    // Dance with Calamity's shape: the loop is one arm of a caster's choice; the choice is asked while the chain is
    // planned, so the picked arm's loop pauses between passes (t8-1034).
    const QStringList r =
        reasonsOf("GenericChoice | Choices$ DBRepeat,DBLose | Defined$ You",
                  kLosePass + QStringLiteral("SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | "
                                             "RepeatOptional$ True | SpellDescription$ Exile a card.\n"
                                             "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | "
                                             "DestinationZone$ Exile\n"));
    EXPECT_FALSE(r.contains(QStringLiteral("repeat:optional-no-pause"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalInsideAChoiceAfterANonHeadShuffleStaysManual)
{
    // The server follows a chain link by link only when a Shuffle opens it; Draw | Shuffle | choice is refused when it
    // resolves, so the verdict must refuse it too.
    const QStringList r = reasonsOf("Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBShuf",
                                    QStringLiteral("SVar:DBShuf:DB$ Shuffle | Defined$ You | SubAbility$ DBChoose\n"
                                                   "SVar:DBChoose:DB$ GenericChoice | Choices$ DBRepeat,DBLose | "
                                                   "Defined$ You\n") +
                                        kLosePass +
                                        QStringLiteral("SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | "
                                                       "RepeatOptional$ True\n"
                                                       "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All"
                                                       " | DestinationZone$ Exile\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:optional-no-pause"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalBeforeACoinFlipAndMoreStaysManual)
{
    // The resolver only pauses in a chain that runs straight through, the links after the loop included.
    const QStringList r = reasonsOf("Repeat | RepeatSubAbility$ DBLose | RepeatOptional$ True | SubAbility$ DBFlip",
                                    kLosePass + QStringLiteral("SVar:DBFlip:DB$ FlipCoin | SubAbility$ DBDraw\n"
                                                               "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:optional-no-pause"))) << r.join(',').toStdString();
}

TEST(RepeatUntilLoopSpec, RepeatOptionalInsideAChoiceAfterALaterShuffleInAShuffleHeadedChainStaysManual)
{
    // Only the link that opens the chain is exempt; a second Shuffle after a plain link is refused when it resolves.
    const QStringList r =
        reasonsOf("Shuffle | Defined$ You | SubAbility$ DBGain",
                  QStringLiteral("SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBShuf\n"
                                 "SVar:DBShuf:DB$ Shuffle | Defined$ You | SubAbility$ DBChoose\n"
                                 "SVar:DBChoose:DB$ GenericChoice | Choices$ DBRepeat,DBLose | Defined$ You\n") +
                      kLosePass +
                      QStringLiteral("SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
                                     "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All"
                                     " | DestinationZone$ Exile\n"));
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:optional-no-pause"))) << r.join(',').toStdString();
}
