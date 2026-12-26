// TRAIN-T8-812-CHANGEZONE-DESTINATION-AND-LIBRARY-PLACEMENT: Focused slice tests
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool abilitiesSupported(const QString &text)
{
    const FaceSupport s = check(text);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}

const char *kHandToCommand =
    "Name:Test Join\nManaCost:2 R\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Command | Optional$ You | ChangeType$ "
    "Card.Creature+Legendary+YouOwn"
    " | ChangeNum$ 1 | RememberChanged$ True | SubAbility$ Crown\n"
    "SVar:Crown:DB$ AlterAttribute | Defined$ Remembered | Attributes$ Commander | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
} // namespace

// Join the Group: a hand pick into the command zone, then the picked card becomes the commander.
TEST(T8812ChangezoneDestinationAndLibraryPlacementTest, HandPickToCommandZoneIsSupported)
{
    EXPECT_TRUE(abilitiesSupported(QString::fromLatin1(kHandToCommand)));
}

// Another destination word the hand pick does not read stays refused.
TEST(T8812ChangezoneDestinationAndLibraryPlacementTest, HandPickToOtherWordsStaysRefused)
{
    QString text = QString::fromLatin1(kHandToCommand);
    text.replace(QStringLiteral("Destination$ Command"), QStringLiteral("Destination$ Sideboard"));
    EXPECT_FALSE(abilitiesSupported(text));
}
