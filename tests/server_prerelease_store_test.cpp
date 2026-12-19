/** @file server_prerelease_store_test.cpp
 *  @brief Durable event records: resume codes and pool round-trips.
 *  @ingroup Tests
 */

#include "server_prerelease_pools.h"
#include "server_prerelease_store.h"

#include <QSet>
#include <QTemporaryDir>
#include <gtest/gtest.h>

namespace
{

PrereleasePoolCard poolCard(const char *name, int count = 1)
{
    PrereleasePoolCard card;
    card.set_name(name);
    card.set_set("fra");
    card.set_count(count);
    return card;
}

TEST(PrereleaseStore, SavesAndReloadsEventsWithTheirPools)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath("events.json");
    PrereleasePoolCard card = poolCard("Grunt", 2);
    card.set_foil(true);
    {
        Server_PrereleaseStore store(path);
        Server_PrereleaseStore::SavedEvent event;
        event.code = "ABC234";
        event.host = "host";
        event.commanderSealed = true;
        event.rounds = 2;
        event.podSize = 3;
        event.roundMinutes = 30;
        event.pools.insert("host", {card});
        store.save(event);
        EXPECT_TRUE(store.contains("ABC234"));
    }

    Server_PrereleaseStore reloaded(path);
    EXPECT_TRUE(reloaded.contains("ABC234"));
    const Server_PrereleaseStore::SavedEvent event = reloaded.get("ABC234");
    EXPECT_EQ(event.host, "host");
    EXPECT_TRUE(event.commanderSealed);
    EXPECT_EQ(event.rounds, 2);
    EXPECT_EQ(event.podSize, 3);
    EXPECT_EQ(event.roundMinutes, 30);
    ASSERT_EQ(event.pools.value("host").size(), 1);
    EXPECT_EQ(event.pools.value("host").first().name(), "Grunt");
    EXPECT_EQ(event.pools.value("host").first().count(), 2);
    EXPECT_TRUE(event.pools.value("host").first().foil());
}

TEST(PrereleaseStore, SavesAndReloadsTheCommanderLimitedRules)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath("events.json");
    {
        Server_PrereleaseStore store(path);
        Server_PrereleaseStore::SavedEvent event;
        event.code = "BOX234";
        event.host = "host";
        event.commanderSealed = true;
        event.commanderLimited.deckSize = 60;
        event.commanderLimited.singleton = false;
        event.commanderLimited.deckSizeIsMinimum = true;
        event.commanderLimited.maxCommanders = 2;
        event.commanderLimited.ignoreColorIdentity = true;
        store.save(event);
    }

    Server_PrereleaseStore reloaded(path);
    const Server_PrereleaseStore::SavedEvent event = reloaded.get("BOX234");
    EXPECT_EQ(event.commanderLimited.deckSize, 60);
    EXPECT_FALSE(event.commanderLimited.singleton);
    EXPECT_TRUE(event.commanderLimited.deckSizeIsMinimum);
    EXPECT_EQ(event.commanderLimited.maxCommanders, 2);
    EXPECT_TRUE(event.commanderLimited.ignoreColorIdentity);
}

TEST(PrereleaseStore, KeepsTheSettingsWhenOnlyPoolsAreSaved)
{
    QTemporaryDir dir;
    Server_PrereleaseStore store(dir.filePath("events.json"));
    Server_PrereleaseStore::SavedEvent event;
    event.code = "XYZ789";
    event.host = "h";
    event.rounds = 5;
    store.save(event);
    store.savePools("XYZ789", {{"p", {poolCard("Dragon")}}});
    const Server_PrereleaseStore::SavedEvent got = store.get("XYZ789");
    EXPECT_EQ(got.rounds, 5);
    ASSERT_EQ(got.pools.value("p").size(), 1);
    EXPECT_EQ(got.pools.value("p").first().name(), "Dragon");
}

TEST(PrereleaseStore, GeneratesDistinctReadableCodes)
{
    QSet<QString> seen;
    for (int i = 0; i < 50; ++i) {
        const QString code = Server_PrereleaseStore::generateCode();
        EXPECT_EQ(code.size(), 6);
        EXPECT_FALSE(code.contains('0') || code.contains('1') || code.contains('I') || code.contains('O'));
        seen.insert(code);
    }
    EXPECT_EQ(seen.size(), 50);
}

TEST(PrereleasePools, KeepsPoolsByEventCodeAndRestoresThem)
{
    Server_PrereleasePools pools;
    pools.registerEvent(1, "host", "ABC234");
    ASSERT_EQ(pools.submit(1, "host", {poolCard("Grunt")}), Server_PrereleasePools::Status::Ok);
    EXPECT_EQ(pools.codeOf(1), "ABC234");
    const auto byCode = pools.poolsByCode();
    ASSERT_TRUE(byCode.contains("ABC234"));

    Server_PrereleasePools resumed;
    resumed.restoreEvent(9, "host", "ABC234", byCode.value("ABC234"));
    QList<PrereleasePoolCard> out;
    EXPECT_EQ(resumed.fetch(9, "host", "host", out), Server_PrereleasePools::Status::Ok);
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().name(), "Grunt");
}

} // namespace
