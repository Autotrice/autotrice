// T8-286 (part 2, part 4 of 5): card-valued references read through the one Defined$ reader.
// `ParentTarget` names the target of the targeted link just before the reading link, and a
// player property carrying a count (`Opponent.LostLifeThisTurn GE3`) keeps only the players it
// measures. Scripts are the real cards' lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkCard(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support, int index = 0)
{
    if (support.abilities.size() <= index) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[index].reasons.join(QLatin1Char(','));
}

} // namespace

// Remorseless Punishment: a Repeat over one target opponent whose pass asks the choice, and every
// branch names that opponent as `ParentTarget`.
TEST(T8_286CardValuedReferencesPart2P4, RepeatTargetIsTheParentTargetOfItsPass)
{
    const FaceSupport support = checkCard(QStringLiteral(
        "A:SP$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBChoose | MaxRepeat$ 2\n"
        "SVar:DBChoose:DB$ GenericChoice | Defined$ ParentTarget | Choices$ Discard,Sacrifice | "
        "FallbackAbility$ LoseLifeFallback | AILogic$ PayUnlessCost\n"
        "SVar:Discard:DB$ LoseLife | LifeAmount$ 5 | Defined$ ParentTarget | UnlessCost$ Discard<2/Card> | "
        "UnlessPayer$ ParentTarget\n"
        "SVar:Sacrifice:DB$ LoseLife | LifeAmount$ 5 | Defined$ ParentTarget | UnlessCost$ "
        "Sac<1/Creature;Planeswalker/creature or planeswalker> | UnlessPayer$ ParentTarget\n"
        "SVar:LoseLifeFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_286Probe, Shapes)
{
    const QList<QPair<QString, QString>> cases = {
        {QStringLiteral("plain"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBLose\n"
                        "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
        {QStringLiteral("repeat"),
         QStringLiteral("A:SP$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBLose | MaxRepeat$ 2\n"
                        "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
        {QStringLiteral("choice"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBChoose\n"
                        "SVar:DBChoose:DB$ GenericChoice | Defined$ ParentTarget | Choices$ Lose\n"
                        "SVar:Lose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
        {QStringLiteral("unless-discard"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBLose\n"
                        "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5 | "
                        "UnlessCost$ Discard<2/Card> | UnlessPayer$ ParentTarget")},
        {QStringLiteral("unless-sac"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBLose\n"
                        "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5 | UnlessCost$ "
                        "Sac<1/Creature;Planeswalker/creature or planeswalker> | UnlessPayer$ ParentTarget")},
        {QStringLiteral("fallback"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBChoose\n"
                        "SVar:DBChoose:DB$ GenericChoice | Defined$ ParentTarget | Choices$ Lose | "
                        "FallbackAbility$ DBFallback\n"
                        "SVar:Lose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5\n"
                        "SVar:DBFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
        {QStringLiteral("fallback-you"),
         QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBChoose\n"
                        "SVar:DBChoose:DB$ GenericChoice | Defined$ You | Choices$ Lose | "
                        "FallbackAbility$ DBFallback\n"
                        "SVar:Lose:DB$ LoseLife | Defined$ You | LifeAmount$ 5\n"
                        "SVar:DBFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
        {QStringLiteral("fallback-repeat"),
         QStringLiteral("A:SP$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBChoose | MaxRepeat$ 2\n"
                        "SVar:DBChoose:DB$ GenericChoice | Defined$ ParentTarget | Choices$ Lose | "
                        "FallbackAbility$ DBFallback\n"
                        "SVar:Lose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5\n"
                        "SVar:DBFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5")},
    };
    for (const auto &[name, script] : cases) {
        const FaceSupport support = checkCard(script);
        EXPECT_TRUE(support.abilities[0].supported) << name.toStdString() << ": "
                                                    << reasonsOf(support).toStdString();
    }
}

// Davros, Dalek Creator: the villainous choice is asked of each opponent who lost three or more
// life this turn (`Opponent.LostLifeThisTurn GE3`).
TEST(T8_286CardValuedReferencesPart2P4, GenericChoiceTakesThePlayersWhoLostEnoughLife)
{
    const FaceSupport support = checkCard(QStringLiteral(
        "A:SP$ VillainousChoice | Defined$ Opponent.LostLifeThisTurn GE3 | Choices$ Draw,Discard\n"
        "SVar:Draw:DB$ Draw | Defined$ You | NumCards$ 1\n"
        "SVar:Discard:DB$ Discard | Defined$ Remembered | NumCards$ 1 | Mode$ TgtChoose"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}
