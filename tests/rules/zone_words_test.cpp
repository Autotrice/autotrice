#include <gtest/gtest.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

using namespace rules;

TEST(ZoneWords, ForgeWordOfNamesEverySeverZone)
{
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::TABLE)), QStringLiteral("Battlefield"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::GRAVE)), QStringLiteral("Graveyard"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::EXILE)), QStringLiteral("Exile"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::HAND)), QStringLiteral("Hand"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::DECK)), QStringLiteral("Library"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::STACK)), QStringLiteral("Stack"));
    EXPECT_EQ(forgeWordOf(QString::fromLatin1(ZoneNames::COMMAND)), QStringLiteral("Command"));
    EXPECT_TRUE(forgeWordOf(QString::fromLatin1(ZoneNames::SIDEBOARD)).isEmpty());
    EXPECT_TRUE(forgeWordOf(QStringLiteral("nowhere")).isEmpty());
}

TEST(ZoneWords, ServerZoneOfInvertsForgeWordOf)
{
    for (const char *zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::HAND, ZoneNames::DECK,
                             ZoneNames::STACK, ZoneNames::COMMAND}) {
        const QString name = QString::fromLatin1(zone);
        EXPECT_EQ(serverZoneOf(forgeWordOf(name)), name);
    }
    EXPECT_TRUE(serverZoneOf(QStringLiteral("Sideboard")).isEmpty());
    EXPECT_TRUE(serverZoneOf(QString()).isEmpty());
}
