// T6-ZONE-ORIGIN-DESTINATION-B: ChangeZone(All) destination combos and Counter destinations. Scripts are made-up
// cards; the support check (checkSupport) is what the coverage report ranks.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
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

bool allSupported(const FaceSupport &s)
{
    bool any = false;
    for (const auto &a : s.abilities) {
        any = true;
        if (!a.supported) {
            return false;
        }
    }
    return any;
}
} // namespace

TEST(T6ZoneOriginDestinationB, ReturnToLibraryAtPositionFromDeathTriggerIsSupported)
{
    // The God-Eternal cycle (and Gandalf, White Rider): "when CARDNAME dies, you may put it into its owner's library
    // third from the top". The card is named by the trigger and re-enters the library at a fixed position.
    const QString text =
        QStringLiteral("Name:Test Eternal\nManaCost:3 B\nTypes:Legendary Creature\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                       "LibraryPosition$ 2\n");
    EXPECT_TRUE(allSupported(checkSupport(CardScript::parse(text).faces[0])));
    const QString second =
        QStringLiteral("Name:Test Rider\nManaCost:3 W\nTypes:Legendary Creature\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                       "LibraryPosition$ 4\n");
    EXPECT_TRUE(allSupported(checkSupport(CardScript::parse(second).faces[0])));
}

TEST(T6ZoneOriginDestinationB, ReturnToLibraryFromTriggeredCardKeepsReadablePositionsOnly)
{
    // A position the server can't place stays manual (an amount, or a negative one: only top/bottom have a word).
    const QString text =
        QStringLiteral("Name:Test Eternal\nManaCost:3 B\nTypes:Legendary Creature\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Library | "
                       "LibraryPosition$ X\n"
                       "SVar:X:Count$Valid Creature.YouCtrl\n");
    EXPECT_FALSE(allSupported(checkSupport(CardScript::parse(text).faces[0])));
}

TEST(T6ZoneOriginDestinationB, ExilePickToGraveyardIsSupported)
{
    // Binding Negotiation / Memory Theft: a card is picked out of exile and put into a graveyard.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Card | Hidden$ True"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Card | Hidden$ True | "
                          "Optional$ True"));
}

TEST(T6ZoneOriginDestinationB, ExilePickToItsOwnZoneStaysManual)
{
    // Moving a card from exile back to exile is not a move the server plans.
    const QStringList reasons =
        reasonsOf("ChangeZone | Origin$ Exile | Destination$ Exile | ChangeType$ Card | Hidden$ True");
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Destination.Exile")));
}
