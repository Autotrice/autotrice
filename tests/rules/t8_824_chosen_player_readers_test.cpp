// t8-824: ChoosePlayer / TwoPiles readers of a chosen player or card (Dawnbreak Reclaimer, Bend or Break shapes).
// Support-level checks on made-up scripts.

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList faceReasons(const char *body, const char *types = "Sorcery")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:") + QString::fromLatin1(types) +
                         QStringLiteral("\n") + QString::fromLatin1(body);
    QStringList out;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const auto &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

const char *kBendOrBreak =
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoosePlayer\n"
    "SVar:DBChoosePlayer:DB$ ChoosePlayer | Defined$ Remembered | Choices$ Player.OpponentOf Remembered | SubAbility$ "
    "DBTwoPiles\n"
    "SVar:DBTwoPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | Chooser$ ChosenPlayer | ChosenPile$ "
    "DBBreak | UnchosenPile$ DBBend | ValidCards$ Land.!token+RememberedPlayerCtrl | Zone$ Battlefield | SubAbility$ "
    "DBCleanupChosen\n"
    "SVar:DBBreak:DB$ DestroyAll | ValidCards$ Land.IsRemembered\n"
    "SVar:DBBend:DB$ TapAll | ValidCards$ Land.IsRemembered\n"
    "SVar:DBCleanupChosen:DB$ Cleanup | ClearChosenPlayer$ True\n";
} // namespace

// Still manual: the server keeps one chosen player per resolve, so a pass's `Chooser$ ChosenPlayer` would read the last
// pass's pick, and every player must separate before any pile is chosen (CR 101.4). The ChoosePlayer link itself is
// read, the TwoPiles is the refused one.
TEST(T8824Test, BendOrBreakStaysManualOnTheChosenPlayerChooser)
{
    const QStringList r = faceReasons(kBendOrBreak);
    EXPECT_TRUE(r.contains(QStringLiteral("defined:TwoPiles.ChosenPlayer")))
        << "REASONS[" << r.join(QLatin1Char(',')).toStdString() << "]";
    EXPECT_FALSE(r.contains(QStringLiteral("defined:ChoosePlayer.Remembered")));
}

// Still manual: the ChoosePlayer prompt is asked while the chain expands, before the ChooseCard link has chosen
// anything, so `Choices$ ChosenCardController` cannot be read there.
TEST(T8824Test, ChosenCardControllerChoicesStaysManual)
{
    const QStringList r = faceReasons(
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBChooseCard\n"
        "SVar:DBChooseCard:DB$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Graveyard | Mandatory$ True | "
        "Defined$ You | RememberChosen$ True | SubAbility$ DBChoosePlayer\n"
        "SVar:DBChoosePlayer:DB$ ChoosePlayer | Choices$ Player.Opponent | Defined$ You | ConditionCheckSVar$ X | "
        "ConditionSVarCompare$ EQ0 | SubAbility$ DBChoosePlayer2\n"
        "SVar:DBChoosePlayer2:DB$ ChoosePlayer | Choices$ ChosenCardController | Defined$ You | ConditionCheckSVar$ X "
        "| SubAbility$ DBChooseCard2\n"
        "SVar:DBChooseCard2:DB$ ChooseCard | Choices$ Creature.YouCtrl | ChoiceZone$ Graveyard | Defined$ "
        "ChosenPlayer | Mandatory$ True | RememberChosen$ True | SubAbility$ DBReturn\n"
        "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Graveyard | Destination$ "
        "Battlefield | Optional$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True | ClearChosenPlayer$ True | ClearRemembered$ True\n"
        "SVar:X:Count$ValidGraveyard Card.Chosen\n",
        "Creature Angel");
    std::cerr << "error: REASONS " << r.join(QLatin1Char(',')).toStdString() << "\n";
    EXPECT_TRUE(r.contains(QStringLiteral("valid:ChoosePlayer.Choices.ChosenCardController")))
        << "REASONS[" << r.join(QLatin1Char(',')).toStdString() << "]";
}

TEST(T8824Test, ChosenPlayerChooserOutsideARepeatPassNeedsAChoosePlayer)
{
    const QStringList r = faceReasons(
        "A:SP$ TwoPiles | Defined$ You | Separator$ You | Chooser$ ChosenPlayer | DefinedCards$ Remembered | "
        "ChosenPile$ DBA\nSVar:DBA:DB$ Draw | NumCards$ 1\n");
    EXPECT_FALSE(r.isEmpty());
}

TEST(T8824Test, RepeatPassChooserMustBeThePassPlayerOrYou)
{
    const QStringList r =
        faceReasons("A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoosePlayer\n"
                    "SVar:DBChoosePlayer:DB$ ChoosePlayer | Defined$ Opponent | Choices$ Player.Opponent\n");
    EXPECT_TRUE(r.contains(QStringLiteral("defined:ChoosePlayer.Opponent"))) << "REASONS";
}
