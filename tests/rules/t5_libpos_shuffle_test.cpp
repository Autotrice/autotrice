// T5A-LIBPOS-SHUFFLE: `Shuffle` / `NoShuffle` / `LibraryPosition` / `DestAltSVar` combinations on ChangeZone.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = support(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const FaceSupport s = support(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

QStringList linkReasons(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
}
} // namespace

TEST(T5LibposShuffle, NoShuffleAfterALaterChangeZoneAllShuffleIsSupported)
{
    // The search leaves the library alone because the next link shuffles it all back.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | NoShuffle$ True | "
                          "SubAbility$ DBShuffle",
                          "SVar:DBShuffle:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | ChangeType$ Card | "
                          "Shuffle$ True\n"));
}

TEST(T5LibposShuffle, NoShuffleWithoutALaterShuffleStaysManual)
{
    const QStringList r =
        reasons("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | NoShuffle$ True");
    EXPECT_TRUE(r.contains(QStringLiteral("zone:ChangeZone.NoShuffle"))) << r.join(',').toStdString();
}

TEST(T5LibposShuffle, NoShuffleFalseChangesNothing)
{
    EXPECT_TRUE(
        linkReasons("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | NoShuffle$ False")
            .isEmpty());
}

TEST(T5LibposShuffle, ShuffleFalseAfterALaterChangeZoneAllShuffleIsSupported)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ False | "
                          "SubAbility$ DBShuffle",
                          "SVar:DBShuffle:DB$ ChangeZoneAll | Origin$ Library | Destination$ Graveyard | ChangeType$ "
                          "Card | Shuffle$ True\n"));
}

TEST(T5LibposShuffle, ShuffleFalseIsSupportedWhenBothBranchPathsShuffle)
{
    EXPECT_TRUE(supported(
        "ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ False | SubAbility$ DBBranch",
        "SVar:Y:Count$Valid Creature.YouCtrl\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ Y | TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse\n"
        "SVar:DBTrue:DB$ Shuffle\n"
        "SVar:DBFalse:DB$ Shuffle\n"));
}

TEST(T5LibposShuffle, ShuffleFalseIsManualWhenOneBranchPathDoesNotShuffle)
{
    const QStringList r = reasons(
        "ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ False | SubAbility$ DBBranch",
        "SVar:Y:Count$Valid Creature.YouCtrl\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ Y | TrueSubAbility$ DBTrue | FalseSubAbility$ DBNothing\n"
        "SVar:DBTrue:DB$ Shuffle\n"
        "SVar:DBNothing:DB$ Nothing\n");
    EXPECT_TRUE(r.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << r.join(',').toStdString();
}

TEST(T5LibposShuffle, RememberedCardsFromHandShuffleIntoLibrary)
{
    // planRemembered puts the cards into the library and shuffles its owner's library.
    EXPECT_TRUE(
        linkReasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Library | Shuffle$ True")
            .isEmpty());
}

TEST(T5LibposShuffle, RememberedCardsFromExileShuffleIntoLibrary)
{
    EXPECT_TRUE(linkReasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Library | "
                            "Shuffle$ True")
                    .isEmpty());
}

TEST(T5LibposShuffle, RememberedCardsShuffleOnlyIntoALibrary)
{
    const QStringList r =
        linkReasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Hand | Shuffle$ True");
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZone.Shuffle"))) << r.join(',').toStdString();
}

TEST(T5LibposShuffle, RememberedCardsRejectAnUnreadShuffleValue)
{
    const QStringList r =
        linkReasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Library | Shuffle$ Maybe");
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZone.Shuffle"))) << r.join(',').toStdString();
}

TEST(T5LibposShuffle, ChangeZoneAllShufflesIntoLibrary)
{
    EXPECT_TRUE(
        supported("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | Shuffle$ True"));
}

TEST(T5LibposShuffle, ChangeZoneAllShuffleThenDrawIsSupported)
{
    // The end of Day's Undoing: shuffle every hand and graveyard in, then draw. The draw reads no library card, so
    // planning it before the shuffle executes changes nothing.
    EXPECT_TRUE(supported("ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | Destination$ Library | "
                          "Shuffle$ True | SubAbility$ DBDraw | UseAllOriginZones$ True",
                          "SVar:DBDraw:DB$ Draw | NumCards$ 7 | Defined$ Player | SubAbility$ DBEnd\n"
                          "SVar:DBEnd:DB$ EndTurn | ConditionPlayerTurn$ True\n"));
}

TEST(T5LibposShuffle, ChangeZoneAllShuffleBeforeALibraryReadStaysManual)
{
    // The dig after the shuffle is planned against the library as it was before it.
    const QStringList r = reasons("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | "
                                  "Shuffle$ True | SubAbility$ DBDig",
                                  "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
                                  "DestinationZone$ Exile\n");
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZoneAll.Shuffle"))) << r.join(',').toStdString();
}

TEST(T5LibposShuffle, ConditionalDestinationAlternativeStaysManual)
{
    // DestAltSVar is a conditional alternative the server does not read yet.
    const QStringList r = reasons("ChangeZone | Origin$ Library | Destination$ Hand | "
                                  "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | ChangeType$ Card",
                                  "SVar:X:1\n");
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZone.DestAltSVar"))) << r.join(',').toStdString();
}
