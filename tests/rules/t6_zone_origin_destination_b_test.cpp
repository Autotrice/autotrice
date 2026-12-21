// T6-ZONE-ORIGIN-DESTINATION-B: ChangeZone(All) destination combos (Library, Hand, Stack...) and Counter
// destinations. Scripts are made-up cards; the support check (checkSupport) is what the coverage report ranks.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

/// A dies trigger whose Execute$ is the ChangeZone link, so the link is judged with the trigger's card in scope
/// (the shape the real cards use).
FaceSupport triggeredSupportOf(const char *body, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature\n"
                                        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                        "ValidCard$ Card.Self | Execute$ TrigReturn\n"
                                        "SVar:TrigReturn:DB$ ") +
                         QString::fromLatin1(body) + QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supportedTriggered(const char *body, const char *extra = "")
{
    const FaceSupport s = triggeredSupportOf(body, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList triggeredReasonsOf(const char *body, const char *extra = "")
{
    const FaceSupport s = triggeredSupportOf(body, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(T6ZoneOriginDestinationB, TriggeredCardReturnToTopOrBottomOfLibraryIsSupported)
{
    // A card the trigger names goes back to the top or the bottom of its owner's library: the library insert the
    // server's undo finds again.
    EXPECT_TRUE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library"));
    EXPECT_TRUE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                   "LibraryPosition$ 0"));
    EXPECT_TRUE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                   "LibraryPosition$ -1"));
}

TEST(T6ZoneOriginDestinationB, TriggeredCardReturnToAMiddleLibraryPosition)
{
    // The God-Eternal cycle / Gandalf, White Rider / Ilharg, the Raze-Boar: "when this dies, you may put it into
    // its owner's library third from the top". The server places the N-th card and the undo addresses it by index.
    EXPECT_TRUE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                   "LibraryPosition$ 2"));
    // A shuffle does not make the position readable: the server refuses the shuffle for an unnamed origin too.
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                    "LibraryPosition$ 2 | Shuffle$ True"));
    const QStringList shuffleReasons = triggeredReasonsOf(
        "ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | LibraryPosition$ 2 | Shuffle$ True");
    EXPECT_TRUE(shuffleReasons.contains(QStringLiteral("param:ChangeZone.Shuffle")));
    // An unreadable position stays manual.
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                    "LibraryPosition$ X",
                                    "SVar:X:Count$Valid Creature.YouCtrl\n"));
}

TEST(T6ZoneOriginDestinationB, TriggeredCardShuffledIntoLibraryStaysManual)
{
    // Bringer of Green Zenith's Twilight / Cavalier of Gales: "when this dies, shuffle it into its owner's library".
    // The card's zone is only known when the move runs (no Origin$), and the server only shuffles after a move from
    // a named zone, so the face stays manual rather than being counted as automated.
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                    "Shuffle$ True"));
    EXPECT_TRUE(triggeredReasonsOf("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                   "Shuffle$ True")
                    .contains(QStringLiteral("param:ChangeZone.Shuffle")));
    // A plain return to the top of the library is read.
    EXPECT_TRUE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library"));
}

TEST(T6ZoneOriginDestinationB, TriggeredCardOtherDestinationsStayManual)
{
    // Only a return to the battlefield or a move into a library is read for a card the trigger names; the server
    // moves it from a graveyard or exile.
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Hand"));
    EXPECT_TRUE(triggeredReasonsOf("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Hand")
                    .contains(QStringLiteral("zone:ChangeZone.Destination.Hand")));
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Command"));
    // A library move with an unread ordering parameter stays manual.
    EXPECT_FALSE(supportedTriggered("ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                                    "LibraryPosition$ 2 | Reorder$ True"));
}

TEST(T6ZoneOriginDestinationB, ChangeZoneAllIntoLibraryRidesALaterShuffle)
{
    // Head Games / Jester's Mask: "target opponent puts the cards from their hand on top of their library, then
    // searches that library and shuffles". The top insertion is fine because the later search shuffles.
    EXPECT_TRUE(supported("SP$ ChangeZoneAll | ValidTgts$ Player | Origin$ Hand | Destination$ Library | "
                          "ChangeType$ Card | SubAbility$ DBSearch",
                          "SVar:DBSearch:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | "
                          "ChangeNum$ 1\n"));
    // Mordenkainen: exchange your hand and library, then shuffle.
    EXPECT_TRUE(supported("SP$ ChangeZoneAll | Origin$ Hand | Destination$ Library | ChangeType$ Card.YouCtrl | "
                          "SubAbility$ DBShuffle",
                          "SVar:DBShuffle:DB$ Shuffle | Defined$ You\n"));
}

TEST(T6ZoneOriginDestinationB, ChangeZoneAllIntoLibraryWithoutALaterShuffle)
{
    // Nothing follows: the cards go on top, which the undo puts back exactly.
    EXPECT_TRUE(supported("SP$ ChangeZoneAll | Origin$ Hand | Destination$ Library | ChangeType$ Card"));
    // A later link that moves library cards again without shuffling would lose the insertion order.
    EXPECT_FALSE(supported("SP$ ChangeZoneAll | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                           "SubAbility$ DBMove",
                           "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | ChangeType$ Card\n"));
    EXPECT_TRUE(reasonsOf("SP$ ChangeZoneAll | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                          "SubAbility$ DBMove",
                          "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | ChangeType$ Card\n")
                    .contains(QStringLiteral("zone:ChangeZoneAll.Destination.Library")));
}

TEST(T6ZoneOriginDestinationB, CounterDestinationBattlefieldStaysManual)
{
    // Desertion puts the countered artifact or creature onto the battlefield. The countered spell entering as a
    // permanent (ETB replacements and triggers) is not resolved yet, so it stays manual.
    EXPECT_FALSE(supported("DB$ Counter | Defined$ Targeted | Destination$ Battlefield"));
    EXPECT_TRUE(reasonsOf("DB$ Counter | Defined$ Targeted | Destination$ Battlefield")
                    .contains(QStringLiteral("zone:Counter.Destination.Battlefield")));
    // A countered spell to a graveyard, hand, exile or library is read.
    EXPECT_TRUE(supported("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Exile"));
    EXPECT_TRUE(supported("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ TopOfLibrary"));
}

TEST(T6ZoneOriginDestinationB, ExilePickIntoAGraveyardIsSupported)
{
    // Binding Negotiation / Memory Theft: a card is picked out of exile and put into a graveyard.
    EXPECT_TRUE(supported("SP$ ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Card | Hidden$ True"));
    EXPECT_TRUE(supported("SP$ ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Card | Hidden$ True | "
                          "Optional$ True"));
    // Exile to exile is not a move.
    EXPECT_FALSE(supported("SP$ ChangeZone | Origin$ Exile | Destination$ Exile | ChangeType$ Card | Hidden$ True"));
}
