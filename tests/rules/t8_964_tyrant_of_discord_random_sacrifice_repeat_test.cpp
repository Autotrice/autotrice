// T8-964: a random Sacrifice inside a Repeat asks nobody (the server draws the permanent with its RNG), so it is
// not an unprompted pick that must stay manual behind an earlier Sacrifice in the same chain (Tyrant of Discord).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kTyrant = "Name:Tyrant of Discord\nManaCost:4 R R R\nTypes:Creature Elemental\nPT:7/7\n"
                      "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                      "Execute$ TrigRepeat | TriggerDescription$ x\n"
                      "SVar:TrigRepeat:DB$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBClear | "
                      "RepeatDefined$ Remembered | RepeatPresent$ Permanent.nonLand | RepeatCompare$ EQ1 | "
                      "SubAbility$ DBCleanup\n"
                      "SVar:DBClear:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBSac\n"
                      "SVar:DBSac:DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent | Amount$ 1 | "
                      "RememberSacrificed$ True | Random$ True\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

QStringList allReasons(const QString &text)
{
    const auto script = CardScript::parse(text);
    const auto support = checkSupport(script.faces.first());
    QStringList all;
    for (const auto &ab : support.abilities) {
        all += ab.reasons;
    }
    all += support.vetoReasons;
    return all;
}
} // namespace

TEST(T8964RandomSacrifice, TyrantOfDiscordIsNotRefusedAfterSacrifice)
{
    const QStringList reasons = allReasons(QString::fromLatin1(kTyrant));
    EXPECT_FALSE(reasons.contains(QStringLiteral("prompt:after-sacrifice"))) << reasons.join(' ').toStdString();
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(0x20)).toStdString();
}

TEST(T8964RandomSacrifice, RandomSacrificeOfAPlayerGroupAsksNobody)
{
    EXPECT_TRUE(
        randomSacrificeAsksNobody(ScriptAbility::parse("DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent | "
                                                       "Amount$ 1 | RememberSacrificed$ True | Random$ True")));
    EXPECT_TRUE(randomSacrificeAsksNobody(
        ScriptAbility::parse("DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | Random$ True")));
}

TEST(T8964RandomSacrifice, ChosenOrOddFormsStillAsk)
{
    EXPECT_FALSE(
        randomSacrificeAsksNobody(ScriptAbility::parse("DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent")));
    EXPECT_FALSE(randomSacrificeAsksNobody(ScriptAbility::parse(
        "DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent | Random$ True | Optional$ True")));
    EXPECT_FALSE(randomSacrificeAsksNobody(
        ScriptAbility::parse("DB$ Sacrifice | Defined$ Remembered | SacValid$ Permanent | Random$ True")));
}

TEST(T8964RandomSacrifice, ARandomSacrificeAfterATokenStaysManual)
{
    const QStringList reasons = allReasons("Name:T\nManaCost:R\nTypes:Sorcery\n"
                                           "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1 | SubAbility$ S\n"
                                           "SVar:S:DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | "
                                           "Random$ True\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("prompt:after-token"))) << reasons.join(' ').toStdString();
}
