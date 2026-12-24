// T8-608: optional prompts after an earlier step. A Sacrifice or Discard that only remembers what it took
// (RememberSacrificed$ / RememberDiscarded$) may pause after an earlier link, like one that does not remember.
// Scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + lines;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}

const QString kInvoke = QStringLiteral(
    "A:SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | RememberSacrificed$ True | SubAbility$ DBLose\n"
    "SVar:DBLose:DB$ LoseLife | Defined$ Targeted | LifeAmount$ 2 | SubAbility$ DBClean | ConditionCheckSVar$ X | "
    "ConditionSVarCompare$ EQ0\n"
    "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBSacE\n"
    "SVar:DBSacE:DB$ Sacrifice | Defined$ Targeted | SacValid$ Enchantment | RememberSacrificed$ True | SubAbility$ "
    "DBLoseE\n"
    "SVar:DBLoseE:DB$ LoseLife | Defined$ Targeted | LifeAmount$ 2 | ConditionCheckSVar$ X | ConditionSVarCompare$ "
    "EQ0\n"
    "SVar:X:Remembered$Amount\n");
} // namespace

TEST(T8608AfterSacrifice, ARepeatedSacrificeThatRemembersWhatItTookIsSupported)
{
    EXPECT_EQ(reasonsOf(kInvoke), QStringList());
}

TEST(T8608AfterSacrifice, ADiscardThatRemembersWhatItTookPausesAfterAnEarlierMove)
{
    EXPECT_EQ(
        reasonsOf("A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | Hidden$ True | "
                  "SubAbility$ DBDisc\n"
                  "SVar:DBDisc:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True\n"),
        QStringList());
}

TEST(T8608AfterSacrifice, AnOptionalSacrificeAfterAnEarlierStepStaysManual)
{
    const QStringList reasons =
        reasonsOf("A:SP$ Token | TokenScript$ c_a_treasure_sac | SubAbility$ DBSac\n"
                  "SVar:DBSac:DB$ Sacrifice | SacValid$ Artifact | Optional$ True | RememberSacrificed$ True\n");
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(' ').toStdString();
}
