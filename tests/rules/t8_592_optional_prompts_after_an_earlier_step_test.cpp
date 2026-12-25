// T8-592: optional prompts after an earlier step. Made-up scripts only.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}
} // namespace

TEST(T8592, AClashOtherwiseBranchPickDoesNotFollowTheWinBranchPick)
{
    // Pulling Teeth: only one branch runs, so the Otherwise discard follows no earlier hand change.
    const QStringList reasons = reasonsOf(
        QStringLiteral("SP$ Clash | ValidTgts$ Player | WinSubAbility$ Win | OtherwiseSubAbility$ Lose"),
        {{QStringLiteral("Win"), QStringLiteral("DB$ Discard | Defined$ Targeted | NumCards$ 2 | Mode$ TgtChoose")},
         {QStringLiteral("Lose"), QStringLiteral("DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ TgtChoose")}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(T8592, ADiscardAfterAClashBranchChangeStillAsksLate)
{
    // A real earlier change before the Clash still keeps the unpaused pick manual.
    const QStringList reasons = reasonsOf(
        QStringLiteral("SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | Optional$ True | SubAbility$ C"),
        {{QStringLiteral("C"), QStringLiteral("DB$ Clash | WinSubAbility$ Win")},
         {QStringLiteral("Win"),
          QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | Optional$ True")}});
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8592, ADestroySacrificeAfterAnEarlierSacrificeIsPaused)
{
    // Burning of Xinye: both sacrifices destroy their picks.
    const QStringList reasons = reasonsOf(
        QStringLiteral("SP$ Sacrifice | Defined$ You | SacValid$ Land | Amount$ 4 | SubAbility$ B | Destroy$ True"),
        {{QStringLiteral("B"), QStringLiteral("DB$ Sacrifice | ValidTgts$ Opponent | SacValid$ Land | Amount$ 4 | "
                                              "Destroy$ True | SubAbility$ D")},
         {QStringLiteral("D"), QStringLiteral("DB$ DamageAll | NumDmg$ 4 | ValidCards$ Creature")}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(T8592, ADestroyDiscardKeyIsNotAcceptedForADiscard)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("SP$ Draw | NumCards$ 1 | SubAbility$ D"),
                  {{QStringLiteral("D"),
                    QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | Destroy$ True")}});
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8592, AParentTargetDiscardAfterATargetedDiscardIsPaused)
{
    // Rakdos Augermage.
    const QStringList reasons =
        reasonsOf(QStringLiteral("AB$ Discard | Cost$ T | Defined$ You | ValidTgts$ Opponent | NumCards$ 1 | Mode$ "
                                 "RevealTgtChoose | SubAbility$ D"),
                  {{QStringLiteral("D"),
                    QStringLiteral("DB$ Discard | Defined$ ParentTarget | NumCards$ 1 | Mode$ RevealYouChoose")}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}
