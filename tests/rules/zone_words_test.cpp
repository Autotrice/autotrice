// The one zone-word table (zone_words.h): every Forge-word to server-zone mapper reads it, so these pin that the
// mappers agree and that a site's own fallback only answers for a word the table lacks.
#include <gtest/gtest.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

using namespace rules;

TEST(ZoneWordsTest, TheTwoMappersAgreeOnEveryWord)
{
    for (const char *word : {"Battlefield", "Graveyard", "Exile", "Hand", "Library", "Stack", "Command", "Sideboard",
                             "Ante", "Any", "All", "battlefield", ""}) {
        const QString shared = serverZoneOfForgeWord(word);
        EXPECT_EQ(ZoneMoveSpec::serverZoneName(word), shared) << word;
        // forgeZoneToServerZone is the same table less the sideboard.
        EXPECT_EQ(forgeZoneToServerZone(word), QString(word) == "Sideboard" ? QString() : shared) << word;
    }
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(" Hand "), QString("hand")); // trims, the primitive does not
    EXPECT_EQ(serverZoneOfForgeWord("Sideboard"), QString(ZoneNames::SIDEBOARD));
}

TEST(ZoneWordsTest, OwnFallbackAnswersOnlyForAWordWithNoZone)
{
    // CR 400.1: the seven play zones plus the sideboard each have their own zone; a reader that defaults to the
    // battlefield must not send a stack or sideboard word there (choose_handler used to).
    EXPECT_EQ(serverZoneOfForgeWordOr("Stack", ZoneNames::TABLE), QString(ZoneNames::STACK));
    EXPECT_EQ(serverZoneOfForgeWordOr("Sideboard", ZoneNames::TABLE), QString(ZoneNames::SIDEBOARD));
    EXPECT_EQ(serverZoneOfForgeWordOr("Hand", ZoneNames::TABLE), QString(ZoneNames::HAND));
    EXPECT_EQ(serverZoneOfForgeWordOr("Library", ZoneNames::EXILE), QString(ZoneNames::DECK));
    EXPECT_EQ(serverZoneOfForgeWordOr("Graveyard", ZoneNames::EXILE), QString(ZoneNames::GRAVE));
    EXPECT_EQ(serverZoneOfForgeWordOr("", ZoneNames::TABLE), QString(ZoneNames::TABLE));
    EXPECT_EQ(serverZoneOfForgeWordOr("Nonsense", ZoneNames::GRAVE), QString(ZoneNames::GRAVE));
}

TEST(ZoneWordsTest, ServerZoneBackToAForgeWord)
{
    EXPECT_EQ(forgeWordOf(ZoneNames::DECK), QString("Library"));
    EXPECT_TRUE(forgeWordOf(ZoneNames::SIDEBOARD).isEmpty());
    // The library is "Library" (an `EffectZone$ Library` static must see it), not the server's "deck".
    EXPECT_EQ(forgeWordOrSelf(ZoneNames::DECK), QString("Library"));
    EXPECT_EQ(forgeWordOrSelf(ZoneNames::SIDEBOARD), QString(ZoneNames::SIDEBOARD));
    // CantTarget / cast-restriction zone lists spell `library` and `command`, not `deck`.
    EXPECT_EQ(lowerForgeWordOrSelf(ZoneNames::DECK), QString("library"));
    EXPECT_EQ(lowerForgeWordOrSelf(ZoneNames::COMMAND), QString("command"));
    EXPECT_EQ(lowerForgeWordOrSelf(ZoneNames::TABLE), QString("battlefield"));
    EXPECT_EQ(lowerForgeWordOrSelf(ZoneNames::GRAVE), QString("graveyard"));
    EXPECT_EQ(lowerForgeWordOrSelf(ZoneNames::EXILE), QString("exile"));
}
