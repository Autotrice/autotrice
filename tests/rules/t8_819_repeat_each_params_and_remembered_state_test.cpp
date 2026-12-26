// t8-819: an activated ability whose RepeatEach reads the remembered set may head a chain like a spell does.
// Whirlpool Warrior's shape: each player's pass remembers the cards it shuffled away and draws that many.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const char *ability, const char *extra)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\nA:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all += a.reasons;
    }
    return all;
}

const char *kBody = "SVar:ShuffleHand:DB$ ChangeZoneAll | Defined$ Player.IsRemembered | Origin$ Hand | "
                    "Destination$ Library | LibraryPosition$ -1 | RememberChanged$ True | Shuffle$ True | "
                    "SubAbility$ WindDraw\n"
                    "SVar:WindDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ DBCleanup\n"
                    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                    "SVar:X:Remembered$Amount\n";

} // namespace

TEST(RepeatEachRememberedT8819, ActivatedAbilityHeadIsNotStale)
{
    const QStringList r = reasonsOf(
        "AB$ RepeatEach | Cost$ R Sac<1/CARDNAME> | RepeatPlayers$ Player | RepeatSubAbility$ ShuffleHand", kBody);
    EXPECT_FALSE(r.contains(QStringLiteral("repeat:Remembered.stale"))) << r.join(",").toStdString();
}

TEST(RepeatEachRememberedT8819, SubAbilityStillStale)
{
    const QStringList r =
        reasonsOf("SP$ Draw | NumCards$ 1 | SubAbility$ Loop",
                  (QByteArray("SVar:Loop:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ ShuffleHand\n") +
                   kBody)
                      .constData());
    EXPECT_TRUE(r.contains(QStringLiteral("repeat:Remembered.stale"))) << r.join(",").toStdString();
}
