// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;
using Zone = ZoneMoveSpec::Zone;

static ZoneMoveSpec parseLine(const char *text)
{
    return ZoneMoveSpec::parse(ScriptAbility::parse(QString::fromLatin1(text)));
}

TEST(ZoneMoveSpec, ReanimateTargeted)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                             "TgtPrompt$ Select target creature card in a graveyard | GainControl$ True");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_FALSE(s.all);
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Graveyard});
    EXPECT_EQ(s.destination, Zone::Battlefield);
    EXPECT_TRUE(s.gainControl);
    EXPECT_FALSE(s.tapped);
}

TEST(ZoneMoveSpec, RegrowthToHand)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card.YouOwn | "
                             "TgtPrompt$ Choose target card in your graveyard");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.destination, Zone::Hand);
    EXPECT_TRUE(s.hasDestination);
    EXPECT_FALSE(s.hasChangeNum);
}

TEST(ZoneMoveSpec, ExileAllGraveyards)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.all);
    EXPECT_EQ(s.changeType, "Card");
    EXPECT_EQ(s.destination, Zone::Exile);
}

TEST(ZoneMoveSpec, MassBounce)
{
    const auto s = parseLine("SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Hand | "
                             "SpellDescription$ Return all creatures to their owners' hands.");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.all);
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Battlefield});
    EXPECT_EQ(s.destination, Zone::Hand);
}

TEST(ZoneMoveSpec, Tutor)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
                             "Mandatory$ True | StackDescription$ SpellDescription");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Library});
    EXPECT_TRUE(s.hasChangeNum);
    EXPECT_EQ(s.changeNum, 1);
}

TEST(ZoneMoveSpec, TappedBasicLand)
{
    const auto s = parseLine("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
                             "ChangeType$ Land.Basic | ChangeTypeDesc$ basic land");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.tapped);
    EXPECT_EQ(s.changeType, "Land.Basic");
}

TEST(ZoneMoveSpec, MultipleOriginsHiddenDefinedPosition)
{
    const auto s = parseLine("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Hand | Destination$ Library | "
                             "LibraryPosition$ -1 | Defined$ Self");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.hidden);
    ASSERT_EQ(s.origins.size(), 2);
    EXPECT_EQ(s.origins[1], Zone::Hand);
    EXPECT_EQ(s.libraryPosition, -1);
    EXPECT_TRUE(s.hasLibraryPosition);
    EXPECT_EQ(s.defined, "Self");
}

TEST(ZoneMoveSpec, AnyOriginAndUnsupported)
{
    const auto s =
        parseLine("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Any});

    const auto bad = parseLine("SP$ ChangeZone | Origin$ Nowhere | Destination$ Hand | ChangeNum$ X | Optional$ True");
    EXPECT_TRUE(bad.unsupported.contains("zone-zone:Nowhere"));
    EXPECT_TRUE(bad.unsupported.contains("expr:ChangeZone.ChangeNum"));
    EXPECT_TRUE(bad.unsupported.contains("zone-param:Optional"));

    EXPECT_TRUE(parseLine("SP$ Draw | NumCards$ 1").unsupported.contains("api:Draw"));
    EXPECT_TRUE(parseLine("SP$ ChangeZone | Origin$ Graveyard").unsupported.contains("zone-zone:"));
}

TEST(ZoneMoveSpec, ReturnTransformedFromExile)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                             "Transformed$ True | GainControl$ True | SubAbility$ DBCleanup");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.transformed);
    EXPECT_TRUE(s.gainControl);
    EXPECT_EQ(s.defined, QStringLiteral("Remembered"));
}

TEST(ZoneMoveSpec, TransformedIsNotReadForChangeZoneAll)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Battlefield | "
                             "Transformed$ True");
    EXPECT_FALSE(s.transformed);
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("zone-param:Transformed")));
}

// Ashcloud Phoenix: "Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Battlefield |
// FaceDown$ True | GainControl$ True".
TEST(ZoneMoveSpec, FaceDownFromGraveyard)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                             "Destination$ Battlefield | FaceDown$ True | GainControl$ True");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.faceDown);
    EXPECT_TRUE(s.gainControl);
    EXPECT_FALSE(s.hasFaceDownPower);
    EXPECT_FALSE(s.hasFaceDownToughness);
}

// Magar of the Magic Strings / Yarus, Roar of the Old Gods: a custom face-down P/T.
TEST(ZoneMoveSpec, FaceDownWithCustomPT)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True | FaceDownPower$ 4 | FaceDownToughness$ 4");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.faceDown);
    EXPECT_TRUE(s.hasFaceDownPower);
    EXPECT_EQ(s.faceDownPower, 4);
    EXPECT_TRUE(s.hasFaceDownToughness);
    EXPECT_EQ(s.faceDownToughness, 4);
}

TEST(ZoneMoveSpec, FaceDownPowerAndToughnessMustBeGivenTogether)
{
    const auto missingToughness =
        parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                  "FaceDown$ True | FaceDownPower$ 4");
    EXPECT_TRUE(missingToughness.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownPower")));

    const auto missingPower =
        parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                  "FaceDown$ True | FaceDownToughness$ 4");
    EXPECT_TRUE(missingPower.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownPower")));
}

TEST(ZoneMoveSpec, FaceDownSetTypeWithoutCreatureStaysManual)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True | FaceDownSetType$ Dragon");
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownSetType")));
}

TEST(ZoneMoveSpec, FaceDownIsNotReadForChangeZoneAll)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True");
    EXPECT_FALSE(s.faceDown);
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("zone-param:FaceDown")));
}

namespace
{
QStringList zoneReasons(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}
const QString kDefinedPlayer = QStringLiteral("param:ChangeZone.DefinedPlayer");
} // namespace

// J4c: "search target player's library for a card and exile it" already worked (J4a); kept as a positive control.
TEST(ZoneMoveSupport, TargetPlayerLibrarySearchToExileStaysAutomated)
{
    EXPECT_TRUE(zoneReasons("Origin$ Library | Destination$ Exile | ValidTgts$ Player | ChangeType$ Card | "
                            "ChangeNum$ 1 | IsCurse$ True")
                    .isEmpty());
}

// J4c: `DefinedPlayer$ Targeted`: each target player searches their own library and puts the card on top.
TEST(ZoneMoveSupport, EachTargetedPlayerSearchesTheirOwnLibrary)
{
    EXPECT_TRUE(zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | "
                            "Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Card | "
                            "ChangeNum$ 1")
                    .isEmpty());
    EXPECT_TRUE(zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                            "ChangeType$ Land | ChangeNum$ 1")
                    .isEmpty());
}

TEST(ZoneMoveSupport, EachTargetedPlayerSearchShapesStayManual)
{
    // Another chooser, remembered or imprinted picks, and a non-player target keep the refusal.
    EXPECT_TRUE(zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                            "ChangeType$ Card | Chooser$ Opponent")
                    .contains(QStringLiteral("param:ChangeZone.Chooser")) ||
                zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                            "ChangeType$ Card | Chooser$ Opponent")
                    .contains(kDefinedPlayer));
    EXPECT_FALSE(zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                             "ChangeType$ Card | Imprint$ True")
                     .isEmpty());
    EXPECT_TRUE(zoneReasons("DefinedPlayer$ Opponent | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                            "ChangeType$ Card | Imprint$ True")
                    .contains(kDefinedPlayer));
    EXPECT_TRUE(zoneReasons("DefinedPlayer$ Targeted | ValidTgts$ Player | Origin$ Library | Destination$ Stack | "
                            "ChangeType$ Card")
                    .contains(kDefinedPlayer));
    EXPECT_FALSE(zoneReasons("DefinedPlayer$ Chosen | ValidTgts$ Player | Origin$ Library | Destination$ Hand | "
                             "ChangeType$ Card")
                     .isEmpty());
}

namespace
{
/// The reasons the first ability of a made-up sorcery is refused for; empty when it is automated.
QStringList chainReasons(const char *script)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(script);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : s.abilities[0].reasons;
}

QStringList eachPlayer(const char *put)
{
    return chainReasons(
        (QByteArray("A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Put\nSVar:Put:") + put + "\n")
            .constData());
}

QStringList eachCard(const char *put)
{
    return chainReasons(
        (QByteArray("A:SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ Put\nSVar:Put:") + put + "\n")
            .constData());
}
} // namespace

// J4c: inside a RepeatEach over players the remembered player is the iteration's player: each of them picks from their
// own hand or library.
TEST(ZoneMoveSupport, EachPlayerPutsFromTheirOwnHand)
{
    EXPECT_TRUE(eachPlayer("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                           "DefinedPlayer$ Remembered | ChangeNum$ 1")
                    .isEmpty());
    EXPECT_TRUE(eachPlayer("DB$ ChangeZone | DefinedPlayer$ Player.IsRemembered | Origin$ Hand | "
                           "Destination$ Battlefield | ChangeType$ Permanent | ChangeNum$ 1")
                    .isEmpty());
}

TEST(ZoneMoveSupport, EachPlayerSearchesTheirOwnLibraryWithTheSameChooser)
{
    EXPECT_TRUE(eachPlayer("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
                           "ChangeType$ Land.Basic | ChangeNum$ 1 | DefinedPlayer$ Player.IsRemembered | "
                           "Chooser$ Player.IsRemembered")
                    .isEmpty());
}

TEST(ZoneMoveSupport, RememberedPlayerOutsideARepeatStaysManual)
{
    // Positive control above: the same link is automated in the loop; alone, nobody is remembered.
    EXPECT_FALSE(chainReasons("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                              "DefinedPlayer$ Remembered | ChangeNum$ 1\n")
                     .isEmpty());
    EXPECT_FALSE(chainReasons("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                              "DefinedPlayer$ Player.IsRemembered | ChangeNum$ 1\n")
                     .isEmpty());
    // A card's owner or controller is not the iteration's player: a player pass has no iteration card to own.
    EXPECT_FALSE(eachPlayer("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | "
                            "DefinedPlayer$ RememberedOwner")
                     .isEmpty());
    // Over cards the iteration card is the remembered one, so its owner is read.
    EXPECT_TRUE(eachCard("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | "
                         "DefinedPlayer$ RememberedOwner")
                    .isEmpty());
}

// J4c: `DefinedPlayer$ ChosenPlayer` names the player an earlier ChoosePlayer link picked.
TEST(ZoneMoveSupport, ChosenPlayerPicksFromTheirOwnGraveyard)
{
    const char *choose = "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ Put\n";
    const QByteArray put = "SVar:Put:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ "
                           "Creature | Hidden$ True | DefinedPlayer$ ChosenPlayer | Chooser$ You | ChangeNum$ 1\n";
    EXPECT_TRUE(chainReasons((QByteArray(choose) + put).constData()).isEmpty());
    // Nothing chose a player: the form stays manual.
    EXPECT_TRUE(chainReasons((QByteArray("A:SP$ Draw | NumCards$ 1 | SubAbility$ Put\n") + put).constData())
                    .contains(kDefinedPlayer));
}

// J4d: ChangeZone conditions on a library search, counters on an Origin$ All return, and what stays manual.
namespace
{
struct J4dCase
{
    const char *script;
    const char *refusedFor; // empty: the whole chain is automated
};
} // namespace

TEST(ZoneMoveJ4d, ConditionedSearchAndAllOriginCountersAreAutomated)
{
    const J4dCase supported[] = {
        // a gated library search reads the generic ConditionPresent/ConditionCompare gate
        {"A:SP$ ChangeZone | ConditionPresent$ Land.YouCtrl | ConditionCompare$ LTX | Origin$ Library | Destination$ "
         "Hand | ChangeType$ Plains | ChangeNum$ 3\nSVar:X:Count$Valid Land.OppCtrl\n",
         ""},
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | Tapped$ True | "
         "ChangeNum$ 1 | ConditionPresent$ Land.YouCtrl | ConditionCompare$ LE4\n",
         ""},
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic+Forest | ChangeNum$ 2 | "
         "ConditionPresent$ Planeswalker.Nissa+YouCtrl | ConditionCompare$ EQ0\n",
         ""},
        // the blink return from any zone with counters
        {"A:SP$ ChangeZone | ValidTgts$ Creature.YouCtrl | Origin$ Battlefield | Destination$ Exile | "
         "RememberChanged$ True | SubAbility$ R\nSVar:R:DB$ ChangeZone | Defined$ Remembered | Origin$ All | "
         "Destination$ Battlefield | WithCountersType$ P1P1 | SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ "
         "True\n",
         ""},
        // #2612: a library search places the counters on the card it puts onto the battlefield
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | Tapped$ True | "
         "WithCountersType$ STUN\n",
         ""},
        // #3216: the found card enters under the targeted player's control
        {"A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ D\nSVar:D:DB$ ChangeZone | Origin$ Library | "
         "Destination$ Battlefield | ChangeType$ Forest | ChangeNum$ 1 | GainControl$ Targeted | Tapped$ True\n",
         ""},
        // already worked before J4d: the other condition readers and the commander moves
        {"A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Hand | ConditionDefined$ "
         "Targeted | ConditionPresent$ Card.Green,Card.Red | ConditionCompare$ EQ0\n",
         ""},
        {"A:AB$ ChangeZone | Cost$ 1 | ChangeType$ Card.IsCommander+YouOwn | ChangeNum$ 1 | Mandatory$ True | "
         "Origin$ Command | Destination$ Battlefield | Hidden$ True | RememberChanged$ True\n",
         ""},
    };
    for (const auto &c : supported) {
        EXPECT_TRUE(chainReasons(c.script).isEmpty())
            << c.script << " -> " << chainReasons(c.script).join(", ").toStdString();
    }
}

TEST(ZoneMoveJ4d, FormsThatStayManualKeepTheirReason)
{
    const J4dCase refused[] = {
        // a library search reads counters only onto the battlefield (#2612), and never a keyword it doesn't run
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | WithCountersType$ STUN\n",
         "ChangeZone.WithCounters"},
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
         "WithCountersType$ Decayed\n",
         "ChangeZone.WithCounters"},
        // the steal-from-hand pick onto the battlefield is automated by #1813; to another zone it stays manual
        {"A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ValidTgts$ Opponent | ChangeType$ Creature | "
         "GainControl$ True | RememberChanged$ True\n",
         "GainControl"},
        {"A:AB$ ChangeZoneAll | Cost$ 2 T | ChangeType$ Card.IsCommander+YouOwn | Origin$ Command,Graveyard | "
         "Destination$ Hand\n",
         "ChangeZoneAll.Origin.Command"},
        {"A:AB$ ChangeZone | Cost$ T | Defined$ Imprinted | Origin$ Command | Destination$ Exile\n",
         "ChangeZone.Origin.Command"},
    };
    for (const auto &c : refused) {
        const QStringList r = chainReasons(c.script);
        EXPECT_FALSE(r.isEmpty()) << c.script;
        EXPECT_TRUE(r.join(QLatin1Char(' ')).contains(QLatin1String(c.refusedFor)))
            << c.script << " -> " << r.join(", ").toStdString();
    }
}

TEST(ZoneMoveJ4d, HandPickNoRevealAndExiledWithGainControlAreAutomated)
{
    const J4dCase supported[] = {
        // Sylvan Library's put-back: a pick from the hand shows nothing, so NoReveal$ True is already what happens
        {"A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True | "
         "NoReveal$ True\n",
         ""},
        // a pick across every player's exile, taking control of what the source exiled
        {"A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | ChangeType$ "
         "Creature.ExiledWithSource | GainControl$ True | Mandatory$ True | ChangeNum$ 1\n",
         ""},
        // T5A-REVEAL-VISIBILITY: a pick from a graveyard shows nothing to the table either, so NoReveal$ True is
        // already what happens.
        {"A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Card | NoReveal$ True\n", ""},
        // automated by #1813: a creature from the targeted opponent's hand onto the battlefield under your control
        {"A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ValidTgts$ Opponent | ChangeType$ Creature | "
         "GainControl$ True | RememberChanged$ True\n",
         ""},
    };
    for (const auto &c : supported) {
        EXPECT_TRUE(chainReasons(c.script).isEmpty())
            << c.script << " -> " << chainReasons(c.script).join(", ").toStdString();
    }
    const J4dCase refused[] = {
        {"A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | NoReveal$ False\n", "NoReveal"},
        {"A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | ChangeType$ Creature | "
         "GainControl$ True\n",
         "GainControl"},
        {"A:SP$ ChangeZone | Origin$ Exile | Destination$ Hand | Hidden$ True | ChangeType$ "
         "Creature.ExiledWithSource | GainControl$ True\n",
         "GainControl"},
    };
    for (const auto &c : refused) {
        const QStringList r = chainReasons(c.script);
        EXPECT_TRUE(r.join(QLatin1Char(' ')).contains(QLatin1String(c.refusedFor)))
            << c.script << " -> " << r.join(", ").toStdString();
    }
}

// R1b: `Duration$ UntilHostLeavesPlay` beyond the targeted battlefield-to-exile move. Faces below are made up.
namespace
{
QStringList linkReasons(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
}
} // namespace

TEST(ZoneMoveHostLeaves, ChangeZoneAllExileCarriesTheDuration)
{
    const auto s =
        parseLine("DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Artifact.OppCtrl | "
                  "Duration$ UntilHostLeavesPlay");
    EXPECT_TRUE(s.all);
    EXPECT_TRUE(s.untilHostLeaves);
    EXPECT_TRUE(
        linkReasons("DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Artifact.OppCtrl | "
                    "Duration$ UntilHostLeavesPlay")
            .isEmpty());
    // From a graveyard with the moved cards remembered.
    EXPECT_TRUE(linkReasons("DB$ ChangeZoneAll | ChangeType$ Creature.cmcLE3+YouOwn | Origin$ Graveyard | "
                            "Destination$ Exile | RememberChanged$ True | Duration$ UntilHostLeavesPlay")
                    .isEmpty());
}

TEST(ZoneMoveHostLeaves, ChangeZoneAllOtherMovesAndDurationsStayManual)
{
    for (const char *text :
         {"DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Graveyard | ChangeType$ Artifact | "
          "Duration$ UntilHostLeavesPlay",
          "DB$ ChangeZoneAll | Origin$ Hand | Destination$ Exile | ChangeType$ Card | Duration$ UntilHostLeavesPlay",
          "DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Artifact | "
          "Duration$ UntilYourNextTurn"}) {
        EXPECT_TRUE(linkReasons(text).contains(QStringLiteral("param:ChangeZoneAll.Duration"))) << text;
    }
}

TEST(ZoneMoveHostLeaves, ChangeZoneBattlefieldPicksAndDefinedAreSupported)
{
    EXPECT_EQ(linkReasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Hidden$ True | "
                          "ChangeType$ Creature.YouCtrl | ChangeNum$ 2 | Duration$ UntilHostLeavesPlay"),
              QStringList{});
    EXPECT_EQ(linkReasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ Self | "
                          "Duration$ UntilHostLeavesPlay"),
              QStringList{});
}

TEST(ZoneMoveHostLeaves, ChangeZoneHandPickIntoExileIsSupported)
{
    EXPECT_EQ(linkReasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
                          "Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1 | Duration$ UntilHostLeavesPlay"),
              QStringList{});
    // A hand move with no ChangeType$ pick, a graveyard move or another duration keeps its reason.
    EXPECT_TRUE(linkReasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ Self | "
                            "Duration$ UntilHostLeavesPlay")
                    .contains(QStringLiteral("param:ChangeZone.Duration")));
    EXPECT_TRUE(linkReasons("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                            "Duration$ UntilHostLeavesPlay")
                    .contains(QStringLiteral("param:ChangeZone.Duration")));
    EXPECT_TRUE(linkReasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                            "Duration$ UntilYourNextTurn")
                    .contains(QStringLiteral("param:ChangeZone.Duration")));
}
