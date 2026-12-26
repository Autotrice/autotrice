// J4b: ChangeZone Chooser$ Targeted on "target player searches their library". Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &ability)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | ") + ability + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}

const QString kBase = QStringLiteral("ValidTgts$ Player | Origin$ Library | ChangeType$ Land.Basic | ");
const QString kChooser = QStringLiteral("param:ChangeZone.Chooser");
const QString kPlayer = QStringLiteral("param:ChangeZone.DefinedPlayer");

/// The reasons of every ability line of a whole face (a chain lives on the first one).
QStringList faceReasons(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

/// A face whose only ability line is @p ability, as a sorcery.
QString face(const QString &ability, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + ability + QLatin1Char('\n') + extra;
}
} // namespace

TEST(ChangezoneChooserRestSpecTest, TargetedPlayerSearchesTheirOwnLibrary)
{
    EXPECT_TRUE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Tapped$ True | Chooser$ Targeted")).isEmpty());
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Hand | Chooser$ TargetedPlayer")).isEmpty());
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Library | LibraryPosition$ 0 | Mandatory$ True | "
                                               "ChangeNum$ 1 | Chooser$ Targeted"))
                    .isEmpty());
}

TEST(ChangezoneChooserRestSpecTest, CasterSearchKeepsItsNarrowShapes)
{
    // Positive control: the caster's search of the target's library into exile.
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Exile | Chooser$ You")).isEmpty());
    // The caster still can't put a found card onto the target's battlefield.
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ You")).contains(kPlayer));
}

TEST(ChangezoneChooserRestSpecTest, NonLibraryTargetedChooserIsNotReadAsASearch)
{
    // The library-search reading of `Chooser$ Targeted` (target player is the searcher) is for a library origin only.
    const QString tail = QStringLiteral(" | Destination$ Exile | ChangeType$ Card | Chooser$ Targeted");
    EXPECT_FALSE(reasons(QStringLiteral("ValidTgts$ Player | Origin$ Graveyard") + tail).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("ValidTgts$ Player | Origin$ Battlefield") + tail).isEmpty());
}

TEST(ChangezoneChooserRestSpecTest, OtherFormsStayManual)
{
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ ChosenPlayer")).contains(kChooser));
    EXPECT_TRUE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ TriggeredPlayer")).contains(kChooser));
    EXPECT_FALSE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | Bogus$ 1")).isEmpty());
    // OriginAlternative$ is read only for the targeted player's own search into their hand (t8-800).
    EXPECT_FALSE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | OriginAlternative$ Graveyard"))
            .isEmpty());
    EXPECT_FALSE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | RememberChanged$ True"))
                     .isEmpty());
}

// Q2a 1): ChangeZoneAll `Defined$ TargetedController | Targeted | ParentTarget` names the player an earlier link
// targeted.
TEST(ChangezoneChooserRestSpecTest, ChangeZoneAllReadsTheEarlierTargetsPlayer)
{
    const QString tail = QStringLiteral(" | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile");
    const QString parent = QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBMove\n");
    for (const char *who : {"Targeted", "TargetedController", "TargetedPlayer"}) {
        const QString child = QStringLiteral("SVar:DBMove:DB$ ChangeZoneAll | Defined$ %1").arg(who) + tail;
        EXPECT_TRUE(faceReasons(parent + child).isEmpty()) << who;
    }
    // ParentTarget names the same lone target.
    EXPECT_TRUE(
        faceReasons(parent + QStringLiteral("SVar:DBMove:DB$ ChangeZoneAll | Defined$ ParentTarget") + tail).isEmpty());
    // Without an earlier target they stay manual.
    for (const char *who : {"Targeted", "TargetedController", "ParentTarget"}) {
        EXPECT_FALSE(faceReasons(face(QStringLiteral("SP$ ChangeZoneAll | Defined$ %1").arg(who) + tail)).isEmpty())
            << who;
    }
    // A link that has its own target keeps the form manual.
    EXPECT_FALSE(faceReasons(face(QStringLiteral("SP$ ChangeZoneAll | Defined$ Targeted | ValidTgts$ Player") + tail))
                     .isEmpty());
    // #2217 reads TargetedOwner (the target card's owner) after a target too.
    EXPECT_TRUE(faceReasons(parent + QStringLiteral("SVar:DBMove:DB$ ChangeZoneAll | Defined$ TargetedOwner") + tail)
                    .isEmpty());
    // Forms the slice does not cover stay manual even after a target.
    EXPECT_FALSE(
        faceReasons(parent + QStringLiteral("SVar:DBMove:DB$ ChangeZoneAll | Defined$ EnchantedController") + tail)
            .isEmpty());
}

// Q2a 1): ChangeZoneAll `Defined$ TriggeredCardOwner | TriggeredCardController | TriggeredDefendingPlayer` reads the
// trigger's record, only where the event fills that field.
TEST(ChangezoneChooserRestSpecTest, ChangeZoneAllReadsTheTriggersPlayer)
{
    const QString tail = QStringLiteral(" | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile");
    auto triggerFace = [&](const QString &trigger, const QString &who) {
        return QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + trigger +
               QStringLiteral(" | Execute$ Trig\nSVar:Trig:DB$ ChangeZoneAll | Defined$ ") + who + tail +
               QLatin1Char('\n');
    };
    const QString dies =
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature");
    const QString taps = QStringLiteral("Mode$ Taps | ValidCard$ Creature");
    const QString attacks = QStringLiteral("Mode$ Attacks | ValidCard$ Creature");
    EXPECT_TRUE(faceReasons(triggerFace(dies, QStringLiteral("TriggeredCardOwner"))).isEmpty());
    EXPECT_TRUE(faceReasons(triggerFace(taps, QStringLiteral("TriggeredCardController"))).isEmpty());
    EXPECT_TRUE(faceReasons(triggerFace(attacks, QStringLiteral("TriggeredDefendingPlayer"))).isEmpty());
    // The wrong event fills no such field.
    EXPECT_FALSE(faceReasons(triggerFace(dies, QStringLiteral("TriggeredDefendingPlayer"))).isEmpty());
    EXPECT_FALSE(faceReasons(triggerFace(taps, QStringLiteral("TriggeredCardOwner"))).isEmpty());
}

// Q2a 2): ChangeZone `DefinedPlayer$ Targeted` with `Imprint$ True` on another player's hand pick.
TEST(ChangezoneChooserRestSpecTest, ImprintOnAnotherPlayersHandPick)
{
    const QString parent = QStringLiteral("A:SP$ Draw | ValidTgts$ Player | SubAbility$ DBExile\n");
    const QString pick = QStringLiteral(
        "SVar:DBExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | Mandatory$ True | "
        "Imprint$ True | DefinedPlayer$ Targeted\n");
    EXPECT_TRUE(faceReasons(parent + pick).isEmpty());
    // Without a targeted player the pick's owner can't be told.
    EXPECT_FALSE(faceReasons(face(QStringLiteral("SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ "
                                                 "Card | Imprint$ True | DefinedPlayer$ Targeted")))
                     .isEmpty());
    // The caster's own pick with Imprint$ is already read.
    EXPECT_TRUE(faceReasons(face(QStringLiteral("SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ "
                                                "Card | Imprint$ True | DefinedPlayer$ You")))
                    .isEmpty());
}

// Q2a 2): ChangeZone `DefinedPlayer$ Targeted` with `RememberChanged$ True` on another player's library pick.
TEST(ChangezoneChooserRestSpecTest, RemembersAnotherPlayersLibraryPick)
{
    const QString search = QStringLiteral(
        "Origin$ Library | Destination$ Library | ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True | "
        "Reveal$ True | Shuffle$ False | DefinedPlayer$ Targeted | Chooser$ You | SubAbility$ DBShuffle");
    const QString shuffle = QStringLiteral("SVar:DBShuffle:DB$ Shuffle | Defined$ You\n");
    const QStringList reasonsOfSearch =
        faceReasons(face(QStringLiteral("SP$ ChangeZone | ValidTgts$ Opponent | ") + search, shuffle));
    EXPECT_TRUE(reasonsOfSearch.isEmpty()) << reasonsOfSearch.join(",").toStdString();
    // `TargetedOwner` names the same player for a player target.
    const QStringList reasonsOfOwner = faceReasons(face(
        QStringLiteral(
            "SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Library | ChangeType$ Card | "
            "ChangeNum$ 1 | RememberChanged$ True | Reveal$ True | Shuffle$ False | DefinedPlayer$ TargetedOwner | "
            "Chooser$ You | SubAbility$ DBShuffle"),
        shuffle));
    EXPECT_TRUE(reasonsOfOwner.isEmpty()) << reasonsOfOwner.join(",").toStdString();
}

// Q2a 2): a triggered damage link remembers a card it picked from the damaged player's library.
TEST(ChangezoneChooserRestSpecTest, TriggeredTargetRemembersItsLibraryPick)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n"
                       "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigExile\n"
                       "SVar:TrigExile:DB$ ChangeZone | DefinedPlayer$ TriggeredTarget | RememberChanged$ True | "
                       "Destination$ Exile | Origin$ Library | ChangeNum$ 1 | ChangeType$ Card.Creature | "
                       "Mandatory$ True\n");
    EXPECT_TRUE(faceReasons(text).isEmpty());
}

// Q2a 3): a pick across a hand and a graveyard (already read) and across a graveyard, hand and library.
TEST(ChangezoneChooserRestSpecTest, MultiZoneTargetedPicks)
{
    EXPECT_TRUE(
        faceReasons(face(QStringLiteral("SP$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | DefinedPlayer$ "
                                        "Targeted | Chooser$ You | ValidTgts$ Opponent | ChangeType$ Card.nonLand | "
                                        "ChangeNum$ 1 | Mandatory$ True")))
            .isEmpty());
    EXPECT_TRUE(faceReasons(face(QStringLiteral(
                                "SP$ ChangeZone | ValidTgts$ Player | ChangeType$ Card.NamedCard | Origin$ "
                                "Graveyard,Hand,Library | DefinedPlayer$ Targeted | Chooser$ You | Destination$ "
                                "Exile | ChangeNum$ 4 | Hidden$ True")))
                    .isEmpty());
}
