/** @file gap_queue_test.cpp
 *  @brief GAP-QUEUE: a finished game's gap report goes into the submission queue as a gap_report item (not
 *         rate limited, capped), and nothing is queued when nothing was recorded or automation is off.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_game.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include "queue_gap_sink.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class GapQueueServer : public FakeServer
{
public:
    gaplog::GapSink *sink = nullptr;
    gaplog::GapSink *getGapSink() const override
    {
        return sink;
    }
};

class GapQueueTest : public ::testing::Test
{
protected:
    QTemporaryDir dir;
    GapQueueServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};

    SubmissionQueue makeQueue(int maxGaps = 2000)
    {
        SubmissionsConfig cfg;
        cfg.maxPerDay = 1; // gap items must not be limited by it
        cfg.maxPendingGaps = maxGaps;
        return SubmissionQueue(cfg, "Servatrice-test", std::make_shared<MemorySubmissionStore>());
    }

    Server_Game *makeGame(bool automate)
    {
        ServerInfo_User creator;
        creator.set_name("A");
        creator.set_user_level(ServerInfo_User::IsRegistered);
        GameConfig config{.creatorInfo = creator,
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        return new Server_Game(config, &room);
    }


};

TEST_F(GapQueueTest, GameEndEnqueuesOneItemWithTheGapPayload)
{
    SubmissionQueue queue = makeQueue();
    gaplog::QueueGapSink sink(&queue);
    server.sink = &sink;
    Server_Game *game = makeGame(true);
    gaplog::recordGap(game, "expr:Draw.NumCards", "Some Card", "A:0", "Draw", "script text");
    gaplog::recordGap(game, "expr:Draw.NumCards", "Some Card", "A:0");
    game->flushGaps("ended");
    game->flushGaps("ended"); // already handed over: no second item
    delete game; // shutdown flush finds nothing left

    const SubmissionList list = queue.list();
    ASSERT_EQ(list.items.size(), 1);
    EXPECT_EQ(list.items[0].kind, SubmissionKind::GapReport);
    EXPECT_TRUE(list.items[0].id.startsWith("gap-"));
    const QJsonObject item = QJsonDocument::fromJson(list.items[0].payloadJson.toUtf8()).object();
    EXPECT_EQ(item.value("kind").toString(), "gap_report");
    EXPECT_EQ(item.value("end_reason").toString(), "ended");
    EXPECT_TRUE(item.value("automation").toBool());
    const QJsonArray gaps = item.value("gaps").toArray();
    ASSERT_EQ(gaps.size(), 1);
    EXPECT_EQ(gaps[0].toObject().value("code").toString(), "expr:Draw.NumCards");
    EXPECT_EQ(gaps[0].toObject().value("count").toInt(), 2);
}

TEST_F(GapQueueTest, LiveGameEnqueuesOnShutdown)
{
    SubmissionQueue queue = makeQueue();
    gaplog::QueueGapSink sink(&queue);
    server.sink = &sink;
    Server_Game *game = makeGame(true);
    gaplog::recordGap(game, "valid:unknown", "Some Card");
    delete game;
    const SubmissionList list = queue.list();
    ASSERT_EQ(list.items.size(), 1);
    EXPECT_EQ(QJsonDocument::fromJson(list.items[0].payloadJson.toUtf8()).object().value("end_reason").toString(),
              "shutdown");
}

TEST_F(GapQueueTest, LiveGameFlushesAfterDebounceAndDeduplicates)
{
    SubmissionQueue queue = makeQueue();
    gaplog::QueueGapSink sink(&queue);
    server.sink = &sink;
    Server_Game *game = makeGame(true);

    gaplog::recordGap(game, "expr:Draw.NumCards", "Card A", "A:0");
    // Tick 1 schedules the deadline at 1 + GAP_LIVE_FLUSH_DELAY_SECONDS; it must not flush during the first 30 ticks.
    for (int i = 0; i < Server_Game::GAP_LIVE_FLUSH_DELAY_SECONDS; ++i) {
        ASSERT_TRUE(QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection));
    }
    EXPECT_TRUE(queue.list().items.isEmpty());

    ASSERT_TRUE(QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection));
    SubmissionList list = queue.list();
    ASSERT_EQ(list.items.size(), 1);
    const QJsonObject first = QJsonDocument::fromJson(list.items[0].payloadJson.toUtf8()).object();
    EXPECT_EQ(first.value("end_reason").toString(), "live");
    ASSERT_EQ(first.value("gaps").toArray().size(), 1);

    // Repeating Card A in the same game must not produce a second queued report.
    gaplog::recordGap(game, "expr:Draw.NumCards", "Card A", "A:0");
    for (int i = 0; i < Server_Game::GAP_LIVE_FLUSH_DELAY_SECONDS + 5; ++i) {
        ASSERT_TRUE(QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection));
    }
    EXPECT_EQ(queue.list().items.size(), 1);

    // A new gap recorded later still flushes when the game shuts down, containing only the new gap.
    gaplog::recordGap(game, "targets:many", "Card B", "SP");
    delete game;
    list = queue.list();
    ASSERT_EQ(list.items.size(), 2);
    QJsonObject liveItem, shutdownItem;
    for (const SubmissionItem &item : list.items) {
        const QJsonObject obj = QJsonDocument::fromJson(item.payloadJson.toUtf8()).object();
        const QString reason = obj.value("end_reason").toString();
        if (reason == "live") {
            liveItem = obj;
        } else if (reason == "shutdown") {
            shutdownItem = obj;
        }
    }
    ASSERT_FALSE(liveItem.isEmpty());
    ASSERT_FALSE(shutdownItem.isEmpty());
    ASSERT_EQ(liveItem.value("gaps").toArray().size(), 1);
    EXPECT_EQ(liveItem.value("gaps").toArray()[0].toObject().value("card").toString(), "Card A");
    const QJsonArray secondGaps = shutdownItem.value("gaps").toArray();
    ASSERT_EQ(secondGaps.size(), 1);
    EXPECT_EQ(secondGaps[0].toObject().value("card").toString(), "Card B");
}

TEST_F(GapQueueTest, NothingRecordedEnqueuesNothing)
{
    SubmissionQueue queue = makeQueue();
    gaplog::QueueGapSink sink(&queue);
    server.sink = &sink;
    Server_Game *game = makeGame(true);
    game->flushGaps("ended");
    delete game;
    EXPECT_TRUE(queue.list().items.isEmpty());
    // An empty report handed straight to the sink is ignored too.
    gaplog::GapReport empty;
    sink.submit(empty);
    EXPECT_TRUE(queue.list().items.isEmpty());
}

TEST_F(GapQueueTest, AutomationOffEnqueuesNothing)
{
    SubmissionQueue queue = makeQueue();
    gaplog::QueueGapSink sink(&queue);
    server.sink = &sink;
    Server_Game *game = makeGame(false);
    gaplog::recordGap(game, "expr:Draw.NumCards", "Some Card", "A:0");
    game->flushGaps("ended");
    delete game;
    EXPECT_TRUE(queue.list().items.isEmpty());
}

TEST_F(GapQueueTest, QueueOffEnqueuesNothingAndFileCopyIsOptional)
{
    SubmissionsConfig off;
    SubmissionQueue offQueue(off, "Servatrice-test"); // no store: off
    gaplog::QueueGapSink sink(&offQueue, dir.filePath("files"));
    server.sink = &sink;
    Server_Game *game = makeGame(true);
    gaplog::recordGap(game, "valid:unknown", "Some Card");
    delete game;
    EXPECT_TRUE(offQueue.list().items.isEmpty());
    EXPECT_EQ(QDir(dir.filePath("files")).entryList({"*.json"}, QDir::Files).size(), 1); // the optional file copy
}

TEST_F(GapQueueTest, EnqueueIsNotRateLimitedButCapDropsTheOldest)
{
    SubmissionQueue queue = makeQueue(3);
    QJsonObject payload;
    payload.insert("game_key", "k");
    payload.insert("gaps", QJsonArray{QJsonObject{{"code", "x"}}});
    QStringList ids;
    for (int i = 0; i < 5; ++i) { // maxPerDay is 1, yet all five are accepted
        const SubmissionOutcome o = queue.enqueueGap(payload, QDateTime::fromSecsSinceEpoch(1796000000 + i, Qt::UTC));
        ASSERT_EQ(o.status, SubmissionOutcome::Status::Ok);
        ids << o.itemId;
    }
    const SubmissionList list = queue.list();
    ASSERT_EQ(list.items.size(), 3);
    EXPECT_EQ(list.items[0].id, ids[2]); // the two oldest were dropped
    EXPECT_EQ(list.items[2].id, ids[4]);
    // Other kinds are untouched by the gap cap.
    QueuedIssueInput issue;
    issue.title = "t";
    issue.body = "b";
    issue.userName = "alice";
    EXPECT_EQ(queue.submitIssue(issue).status, SubmissionOutcome::Status::Ok);
    EXPECT_EQ(queue.enqueueGap(payload).status, SubmissionOutcome::Status::Ok);
    EXPECT_EQ(queue.list().total, 4);
    EXPECT_EQ(queue.list().items.size(), 4);
}

TEST_F(GapQueueTest, ListAndAckHandleTheNewKind)
{
    SubmissionQueue queue = makeQueue();
    QJsonObject payload;
    payload.insert("id", "attacker-id"); // payload cannot overwrite the queue's own fields
    payload.insert("kind", "priority_deck");
    payload.insert("game_key", "k");
    const SubmissionOutcome o = queue.enqueueGap(payload);
    ASSERT_EQ(o.status, SubmissionOutcome::Status::Ok);
    SubmissionList list = queue.list();
    ASSERT_EQ(list.items.size(), 1);
    EXPECT_EQ(list.items[0].id, o.itemId);
    EXPECT_EQ(list.items[0].kind, SubmissionKind::GapReport);
    EXPECT_EQ(list.items[0].submitter, "server");
    const SubmissionAckResult ack = queue.acknowledge({o.itemId, o.itemId}, "mod");
    EXPECT_EQ(ack.acked, 1);
    EXPECT_EQ(ack.ignored, 1);
    EXPECT_TRUE(queue.list().items.isEmpty());
    SubmissionFilter handled;
    handled.status = SubmissionFilter::Status::Handled;
    ASSERT_EQ(queue.list(handled).items.size(), 1);
    EXPECT_EQ(queue.list(handled).items[0].handledBy, "mod");
}

TEST(GapQueueConfigTest, MaxPendingGapsDefaultsAndReads)
{
    auto get = [](const QMap<QString, QVariant> &m) {
        return [m](const QString &k, const QVariant &d) { return m.value(k, d); };
    };
    EXPECT_EQ(SubmissionsConfig::fromSettings(get({})).maxPendingGaps, 2000);
    EXPECT_EQ(SubmissionsConfig::fromSettings(get({{"submissions/max_pending_gaps", 7}})).maxPendingGaps, 7);
}

} // namespace
