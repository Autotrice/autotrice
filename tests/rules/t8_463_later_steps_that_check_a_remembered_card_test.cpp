// T8-463: later steps of one resolve that check a remembered card.
// One link moves or picks cards and remembers them, a later link is gated on that remembered set, and an ungated
// tail follows it. The guard of the gated step reads the remembered set when the step runs, so a tail that reads
// nothing from it (a Shuffle) must not turn the whole chain manual. The write table still counts a Shuffle as a
// write: only the later-link walks use the narrower test.
// Scripts are made-up cards, shaped like Signal the Clans.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    FaceSupport support = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

// Signal the Clans: search three creatures, remember them, choose one at random when they have three different
// names, move the chosen one to hand, then shuffle.
const char *kRememberThenChoose = "Name:Test Remembered Choice\nManaCost:R G\nTypes:Instant\n"
                                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Creature | "
                                  "ChangeNum$ 3 | RememberChanged$ True | Reveal$ True | Shuffle$ False | "
                                  "SubAbility$ DBChoose\n"
                                  "SVar:DBChoose:DB$ ChooseCard | Defined$ You | Amount$ 1 | AtRandom$ True | "
                                  "Choices$ Card.IsRemembered | ChoiceZone$ Library | ConditionCheckSVar$ X | "
                                  "ConditionSVarCompare$ EQ3 | SubAbility$ DBShuffle\n"
                                  "SVar:DBShuffle:DB$ Shuffle | Defined$ You\n"
                                  "SVar:X:Remembered$DifferentCardNames\n";
} // namespace

TEST(T8_463LaterStepsRemembered, AGatedChoiceAmongRememberedCardsIsSupported)
{
    const QStringList reasons = reasonsOf(kRememberThenChoose);
    EXPECT_FALSE(has(reasons, "condition:Remembered")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "condition:after-changezone")) << reasons.join(',').toStdString();
}

// The real script, verbatim from the cardsfolder: the same chain plus Reveal, AtRandom, ChoiceZone and the cleanup.
TEST(T8_463LaterStepsRemembered, SignalTheClansIsSupported)
{
    const QStringList reasons = reasonsOf(
        "Name:Signal the Clans\nManaCost:R G\nTypes:Instant\n"
        "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Creature | ChangeNum$ 3 | "
        "RememberChanged$ True | Reveal$ True | Shuffle$ False | StackDescription$ SpellDescription | "
        "SubAbility$ DBChoose | SpellDescription$ Search your library for three creature cards and reveal them.\n"
        "SVar:DBChoose:DB$ ChooseCard | Defined$ You | Amount$ 1 | AtRandom$ True | Choices$ Card.IsRemembered | "
        "ChoiceZone$ Library | SubAbility$ DBChange | StackDescription$ None | ConditionCheckSVar$ X | "
        "ConditionSVarCompare$ EQ3\n"
        "SVar:DBChange:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ ChosenCard | "
        "StackDescription$ None | SubAbility$ DBShuffle | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3\n"
        "SVar:DBShuffle:DB$ Shuffle | Defined$ You | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Remembered$DifferentCardNames\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Whirlpool Whelm: Clash, a win branch that remembers the target, then a size gate on Remembered$Amount. The guard
// reads a snapshot of the remembered set taken when the gated link is planned, and the set comes from a branch that
// may not have run, so it stays manual until the guard can read the live set.
TEST(T8_463LaterStepsRemembered, WhirlpoolWhelmStaysManualUntilTheGuardReadsTheLiveSet)
{
    const QStringList reasons =
        reasonsOf("Name:Whirlpool Whelm\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ Clash | ValidTgts$ Creature | WinSubAbility$ DBLibrary | SubAbility$ DBDeclined\n"
                  "SVar:DBLibrary:DB$ ChangeZone | DefinedPlayer$ TargetedController | Origin$ Battlefield | "
                  "Destination$ Library | LibraryPosition$ 0 | RememberChanged$ True | ChangeType$ Card.targetedBy | "
                  "Hidden$ True | Chooser$ You\n"
                  "SVar:DBDeclined:DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Hand | "
                  "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(has(reasons, "condition:Remembered")) << reasons.join(',').toStdString();
}

TEST(T8_463LaterStepsRemembered, ATailThatReadsTheStepStaysManual)
{
    // Same chain, but the ungated tail is a Draw: skipping the gated choice would leave it working from a result
    // that never happened, so the guard is still refused.
    QString text = QString::fromLatin1(kRememberThenChoose);
    text.replace(QStringLiteral("SVar:DBShuffle:DB$ Shuffle | Defined$ You"),
                 QStringLiteral("SVar:DBShuffle:DB$ Draw | NumCards$ 1"));
    const QStringList reasons = reasonsOf(text.toLatin1().constData());
    EXPECT_TRUE(has(reasons, "condition:Remembered") || has(reasons, "condition:after-changezone"))
        << reasons.join(',').toStdString();
}

TEST(T8_463LaterStepsRemembered, ShuffleWritesForTheEarlierLinks)
{
    // The narrow tail test does not change the write table: a gate on the library's contents is still disturbed by
    // a Shuffle before it.
    EXPECT_FALSE(linkfacts::Writes::isNeutral(QStringLiteral("Shuffle")));
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(QStringLiteral("DB$ Shuffle | Defined$ You")));
    linkfacts::Reads reads;
    reads.facts.bits = linkfacts::Library;
    EXPECT_TRUE(linkfacts::conflicts(reads, writes));
}

TEST(T8_463LaterStepsRemembered, ATailShuffleIsNeutralForTheLaterLinkWalk)
{
    EXPECT_TRUE(linkfacts::Writes::tailNeutral(ScriptAbility::parse(QStringLiteral("DB$ Shuffle | Defined$ You"))));
    EXPECT_TRUE(linkfacts::Writes::tailNeutral(ScriptAbility::parse(QStringLiteral("DB$ Cleanup"))));
    EXPECT_FALSE(linkfacts::Writes::tailNeutral(ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1"))));
    // A Shuffle that names what an earlier step remembered reads it: not neutral.
    EXPECT_FALSE(
        linkfacts::Writes::tailNeutral(ScriptAbility::parse(QStringLiteral("DB$ Shuffle | Defined$ RememberedOwner"))));
}
