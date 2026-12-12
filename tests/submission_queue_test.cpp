/** @file submission_queue_test.cpp
 *  @brief Tests for the server's submission queue: priority decks and issue reports, validation, limits, file
 *  format, admin list/ack, and the default-on / explicit-off configuration.
 *  @ingroup Tests
 */
#include "submission_queue.h"
#include "submission_store_sql.h"

#include "gtest/gtest.h"
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <memory>
#include <QMap>
#include <QSet>
#include <QCoreApplication>
#include <QLibraryInfo>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>


namespace
{
using Status = SubmissionOutcome::Status;

PriorityDeckInput sample(int variant = 0)
{
    PriorityDeckInput in;
    in.deckName = "Brago Flicker";
    in.commander = "Brago, King Eternal";
    in.url = "https://archidekt.com/decks/1";
    in.notes = "Panharmonicon matters most";
    in.decklist = "1 Brago, King Eternal\n1x Sol Ring\n\n2 Island\n";
    if (variant > 0) {
        in.decklist += QString("1 Variant Card %1\n").arg(variant);
    }
    in.userName = "alice";
    return in;
}

QueuedIssueInput issue()
{
    QueuedIssueInput in;
    in.title = "Stack shows twice";
    in.body = "Line one\nLine two\twith tab";
    in.gameId = 42;
    in.clientVersion = "2.99.1";
    in.userName = "alice";
    return in;
}

const QDateTime t0 = QDateTime::fromSecsSinceEpoch(1796000000, Qt::UTC);

class SubmissionQueueTest : public ::testing::Test
{
protected:
    std::shared_ptr<MemorySubmissionStore> store = std::make_shared<MemorySubmissionStore>();
    SubmissionQueue make(int maxPerDay = 5)
    {
        SubmissionsConfig cfg;
        cfg.maxPerDay = maxPerDay;
        return SubmissionQueue(cfg, "Servatrice-test", store);
    }
    /// Every stored row, any status.
    QList<SubmissionItem> all()
    {
        SubmissionFilter f;
        f.status = SubmissionFilter::Status::Any;
        return store->query(f);
    }
    QJsonObject readJson(const QString &id)
    {
        for (const SubmissionItem &item : all()) {
            if (item.id == id) {
                return QJsonDocument::fromJson(item.payloadJson.toUtf8()).object();
            }
        }
        ADD_FAILURE() << "no row " << id.toStdString();
        return {};
    }
};

TEST_F(SubmissionQueueTest, DeckIsStoredAsJsonWithServerContext)
{
    auto s = make();
    const auto out = s.submitDeck(sample(), t0);
    ASSERT_EQ(out.status, Status::Ok);
    EXPECT_EQ(out.cardLines, 3);
    EXPECT_TRUE(out.itemId.startsWith("deck-2026"));
    ASSERT_EQ(all().size(), 1);
    const QJsonObject item = readJson(out.itemId);
    EXPECT_EQ(item["id"].toString(), out.itemId);
    EXPECT_EQ(item["kind"].toString(), "priority_deck");
    EXPECT_EQ(item["submitter"].toString(), "alice");
    EXPECT_EQ(item["server_version"].toString(), "Servatrice-test");
    EXPECT_EQ(item["created_unix"].toDouble(), 1796000000.0);
    EXPECT_EQ(item["deck_name"].toString(), "Brago Flicker");
    EXPECT_EQ(item["commander"].toString(), "Brago, King Eternal");
    EXPECT_EQ(item["url"].toString(), "https://archidekt.com/decks/1");
    EXPECT_EQ(item["notes"].toString(), "Panharmonicon matters most");
    EXPECT_EQ(item["decklist"].toString(), "1 Brago, King Eternal\n1 Sol Ring\n2 Island");
}

TEST_F(SubmissionQueueTest, NotesAndNameStayOneLine)
{
    auto s = make();
    auto in = sample();
    in.notes = "line one\n# tier: 1\nline\ttwo\x01";
    in.deckName = "Evil\r\n# tier: 1";
    const auto out = s.submitDeck(in, t0);
    ASSERT_EQ(out.status, Status::Ok);
    const QJsonObject item = readJson(out.itemId);
    EXPECT_EQ(item["notes"].toString(), "line one # tier: 1 line two");
    EXPECT_EQ(item["deck_name"].toString(), "Evil # tier: 1");
}

TEST_F(SubmissionQueueTest, IdsAreUniqueEvenInTheSameSecond)
{
    auto s = make(0);
    QSet<QString> ids;
    for (int i = 0; i < 20; ++i) {
        const auto out = s.submitDeck(sample(i), t0);
        ASSERT_EQ(out.status, Status::Ok);
        ids.insert(out.itemId);
    }
    EXPECT_EQ(ids.size(), 20);
}

TEST_F(SubmissionQueueTest, BannerCardWinsWhenInDecklistElseCommanderField)
{
    auto s = make(0);
    auto in = sample();
    in.bannerCard = "  sol ring ";
    in.commander = "Someone Else";
    auto out = s.submitDeck(in, t0);
    ASSERT_EQ(out.status, Status::Ok);
    EXPECT_EQ(readJson(out.itemId)["commander"].toString(), "sol ring");

    in = sample(1);
    in.bannerCard = "Not In The Deck";
    out = s.submitDeck(in, t0);
    ASSERT_EQ(out.status, Status::Ok);
    EXPECT_EQ(readJson(out.itemId)["commander"].toString(), "Brago, King Eternal");

    in = sample(2);
    in.commander.clear();
    in.bannerCard = "Brago, King Eternal";
    EXPECT_EQ(s.submitDeck(in, t0).status, Status::Ok);
}

TEST_F(SubmissionQueueTest, NoCommanderIsInvalidWithAMessage)
{
    auto s = make();
    auto in = sample();
    in.commander = " + ";
    in.bannerCard = "Missing Card";
    const auto out = s.submitDeck(in, t0);
    EXPECT_EQ(out.status, Status::Invalid);
    EXPECT_TRUE(out.message.contains("commander"));
    in.bannerCard.clear();
    in.commander.clear();
    EXPECT_EQ(s.submitDeck(in, t0).status, Status::Invalid);
    EXPECT_TRUE(all().isEmpty());
}

TEST_F(SubmissionQueueTest, PendingExactDuplicateRejectedUntilHandled)
{
    auto s = make(0);
    const auto first = s.submitDeck(sample(), t0);
    ASSERT_EQ(first.status, Status::Ok);
    auto again = sample();
    again.userName = "bob";
    again.deckName = "Renamed";
    again.decklist = "2 island\n1 SOL RING\n1 Brago, King Eternal"; // same cards, other order and case
    const auto dup = s.submitDeck(again, t0.addSecs(5));
    EXPECT_EQ(dup.status, Status::Invalid);
    EXPECT_TRUE(dup.message.contains("already"));
    EXPECT_EQ(all().size(), 1);

    again.decklist += "\n1 One More Card"; // a different deck is fine
    EXPECT_EQ(s.submitDeck(again, t0.addSecs(6)).status, Status::Ok);

    // Once an admin has handled it the same list may come back.
    s.acknowledge({first.itemId}, "mod");
    EXPECT_EQ(s.submitDeck(sample(), t0.addSecs(7)).status, Status::Ok);
}

TEST_F(SubmissionQueueTest, IssueReportStoredWithContext)
{
    auto s = make();
    const auto out = s.submitIssue(issue(), t0);
    ASSERT_EQ(out.status, Status::Ok);
    EXPECT_TRUE(out.itemId.startsWith("issue-"));
    const QJsonObject item = readJson(out.itemId);
    EXPECT_EQ(item["kind"].toString(), "issue_report");
    EXPECT_EQ(item["title"].toString(), "Stack shows twice");
    EXPECT_EQ(item["body"].toString(), "Line one\nLine two\twith tab");
    EXPECT_EQ(item["game_id"].toInt(), 42);
    EXPECT_EQ(item["client_version"].toString(), "2.99.1");
    EXPECT_EQ(item["submitter"].toString(), "alice");
    EXPECT_EQ(item["server_version"].toString(), "Servatrice-test");
    EXPECT_TRUE(item.contains("created"));

    auto noGame = issue();
    noGame.gameId = -1;
    const auto out2 = s.submitIssue(noGame, t0);
    ASSERT_EQ(out2.status, Status::Ok);
    EXPECT_FALSE(readJson(out2.itemId).contains("game_id"));
}

TEST_F(SubmissionQueueTest, IssueReportValidation)
{
    auto s = make();
    auto bad = [&](auto mutate) {
        auto in = issue();
        mutate(in);
        return s.submitIssue(in, t0).status;
    };
    EXPECT_EQ(bad([](auto &in) { in.title = " \n"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.title = QString(121, 't'); }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.body = "  \n"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.body = QString(8001, 'b'); }), Status::Invalid);
    EXPECT_TRUE(all().isEmpty());
    auto edge = issue();
    edge.title = QString(120, 't');
    edge.body = QString(8000, 'b');
    EXPECT_EQ(s.submitIssue(edge, t0).status, Status::Ok);
}

TEST_F(SubmissionQueueTest, NoStoreOrUnreadyStoreRefusesAndWritesNothing)
{
    SubmissionQueue s{SubmissionsConfig{}, "v"};
    EXPECT_EQ(s.submitDeck(sample(), t0).status, Status::NotConfigured);
    EXPECT_EQ(s.submitIssue(issue(), t0).status, Status::NotConfigured);
    EXPECT_TRUE(s.list().items.isEmpty());
    EXPECT_EQ(s.acknowledge({"deck-x"}, "mod").acked, 0);
    EXPECT_TRUE(all().isEmpty());
}

TEST_F(SubmissionQueueTest, InvalidDeckInputs)
{
    auto s = make();
    auto bad = [&](auto mutate) {
        auto in = sample();
        mutate(in);
        return s.submitDeck(in, t0).status;
    };
    EXPECT_EQ(bad([](auto &in) { in.deckName = " \n"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.deckName = QString(101, 'a'); }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.url = "javascript:alert(1)"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.notes = QString(1001, 'n'); }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.decklist = "\n \n"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.decklist = "Sol Ring"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.decklist = "0 Sol Ring"; }), Status::Invalid);
    EXPECT_EQ(bad([](auto &in) { in.decklist = "1 # name: x"; }), Status::Invalid);
    EXPECT_TRUE(all().isEmpty());
}

TEST_F(SubmissionQueueTest, CardLineCountBounds)
{
    auto s = make(0);
    auto in = sample();
    in.decklist.clear();
    for (int i = 0; i < 250; ++i) {
        in.decklist += QString("1 Card %1\n").arg(i);
    }
    in.bannerCard = "Card 0";
    EXPECT_EQ(s.submitDeck(in, t0).status, Status::Ok);
    in.decklist += "1 One Too Many\n";
    EXPECT_EQ(s.submitDeck(in, t0).status, Status::Invalid);
}

TEST_F(SubmissionQueueTest, PartnersJoinedWithPlus)
{
    auto s = make();
    auto in = sample();
    in.commander = "Thrasios, Triton Hero  +  Tymna the Weaver";
    const auto out = s.submitDeck(in, t0);
    ASSERT_EQ(out.status, Status::Ok);
    EXPECT_EQ(readJson(out.itemId)["commander"].toString(),
              "Thrasios, Triton Hero + Tymna the Weaver");
}

TEST_F(SubmissionQueueTest, DecksAreLimitedPerAccountAndReportsAreNot)
{
    auto s = make();
    for (int i = 0; i < 5; ++i) {
        ASSERT_EQ(s.submitDeck(sample(i), t0.addSecs(i)).status, Status::Ok);
    }
    const auto sixth = s.submitDeck(sample(9), t0.addSecs(10));
    EXPECT_EQ(sixth.status, Status::RateLimited);
    EXPECT_GT(sixth.retryAfterSeconds, 0);
    EXPECT_EQ(all().size(), 5);

    for (int i = 0; i < 20; ++i) {
        ASSERT_EQ(s.submitIssue(issue(), t0.addSecs(20 + i)).status, Status::Ok);
    }
    EXPECT_EQ(all().size(), 25);

    auto other = sample(9);
    other.userName = "bob";
    EXPECT_EQ(s.submitDeck(other, t0.addSecs(10)).status, Status::Ok); // per account
    EXPECT_EQ(s.submitDeck(sample(10), t0.addSecs(86400 + 1)).status, Status::Ok); // window slides
}

TEST_F(SubmissionQueueTest, InvalidDoesNotUseAllowance)
{
    auto s = make(1);
    auto bad = sample();
    bad.decklist = "nonsense";
    EXPECT_EQ(s.submitDeck(bad, t0).status, Status::Invalid);
    EXPECT_EQ(s.submitDeck(sample(), t0).status, Status::Ok);
}

/// A store whose table could not be created.
class NotReadyStore : public MemorySubmissionStore
{
public:
    [[nodiscard]] bool isReady() const override
    {
        return false;
    }
};

TEST_F(SubmissionQueueTest, NotReadyStoreAnswersNotConfigured)
{
    SubmissionQueue s{SubmissionsConfig{}, "v", std::make_shared<NotReadyStore>()};
    EXPECT_EQ(s.submitDeck(sample(), t0).status, Status::NotConfigured);
    EXPECT_EQ(s.enqueueGap(QJsonObject{{"game_key", "k"}}, t0).status, Status::NotConfigured);
    EXPECT_FALSE(s.isEnabled());
}

TEST_F(SubmissionQueueTest, ListShowsPendingOldestFirstWithFullPayload)
{
    auto s = make(0);
    const auto a = s.submitDeck(sample(1), t0.addSecs(10));
    const auto b = s.submitIssue(issue(), t0.addSecs(5));
    const auto c = s.submitDeck(sample(2), t0.addSecs(20));
    const SubmissionList list = s.list();
    ASSERT_EQ(list.items.size(), 3);
    EXPECT_EQ(list.total, 3);
    EXPECT_EQ(list.items[0].id, b.itemId);
    EXPECT_EQ(list.items[0].kind, SubmissionKind::IssueReport);
    EXPECT_EQ(list.items[1].id, a.itemId);
    EXPECT_EQ(list.items[2].id, c.itemId);
    EXPECT_EQ(list.items[0].created, 1796000005);
    EXPECT_EQ(QJsonDocument::fromJson(list.items[0].payloadJson.toUtf8()).object()["title"].toString(),
              "Stack shows twice");
    // Only what the submitter sent plus the username and server version: no ip/email/internal id fields.
    const QJsonObject deck = QJsonDocument::fromJson(list.items[1].payloadJson.toUtf8()).object();
    for (const char *forbidden : {"ip", "ip_address", "email", "user_id", "clientid", "address"}) {
        EXPECT_FALSE(deck.contains(forbidden)) << forbidden;
    }
}

TEST_F(SubmissionQueueTest, ListFiltersByKindStatusSinceAndPages)
{
    auto s = make(0);
    std::vector<QString> ids;
    for (int i = 0; i < 5; ++i) {
        ids.push_back(s.submitDeck(sample(i), t0.addSecs(i)).itemId);
    }
    const auto issueOut = s.submitIssue(issue(), t0.addSecs(2));
    EXPECT_EQ(s.acknowledge({QString(ids[0])}, "mod", t0).acked, 1);

    SubmissionFilter f;
    f.kind = SubmissionKind::IssueReport;
    EXPECT_EQ(s.list(f).items.size(), 1);
    EXPECT_EQ(s.list(f).items[0].id, issueOut.itemId);

    f = SubmissionFilter();
    EXPECT_EQ(s.list(f).total, 5); // pending is the default: 4 decks + 1 issue
    f.status = SubmissionFilter::Status::Handled;
    ASSERT_EQ(s.list(f).items.size(), 1);
    EXPECT_EQ(s.list(f).items[0].handledBy, "mod");
    EXPECT_EQ(s.list(f).items[0].handledAt, t0.toSecsSinceEpoch());
    EXPECT_TRUE(s.list(f).items[0].handled);
    f.status = SubmissionFilter::Status::Any;
    EXPECT_EQ(s.list(f).total, 6);

    f = SubmissionFilter();
    f.since = 1796000000 + 3;
    EXPECT_EQ(s.list(f).total, 2); // decks at +3 and +4

    f = SubmissionFilter();
    f.limit = 2;
    SubmissionList page = s.list(f);
    EXPECT_EQ(page.items.size(), 2);
    EXPECT_EQ(page.more, 3);
    f.offset = 2;
    page = s.list(f);
    EXPECT_EQ(page.items.size(), 2);
    EXPECT_EQ(page.more, 1);
    f.offset = 4;
    page = s.list(f);
    EXPECT_EQ(page.items.size(), 1);
    EXPECT_EQ(page.more, 0);
    f.limit = 100000; // clamped
    f.offset = 0;
    EXPECT_EQ(s.list(f).items.size(), 5);
}

TEST_F(SubmissionQueueTest, PageSizeIsCappedAtFifty)
{
    EXPECT_EQ(SubmissionQueue::maxListLimit, 50);
    auto s = make(0);
    for (int i = 0; i < 60; ++i) {
        ASSERT_EQ(s.submitDeck(sample(i), t0.addSecs(i)).status, Status::Ok);
    }
    SubmissionFilter f;
    f.limit = 100000;
    SubmissionList page = s.list(f);
    EXPECT_EQ(page.items.size(), 50);
    EXPECT_EQ(page.more, 10);
    EXPECT_EQ(page.total, 60);
    f.offset = 50;
    page = s.list(f);
    EXPECT_EQ(page.items.size(), 10);
    EXPECT_EQ(page.more, 0);
    EXPECT_EQ(s.list().items.size(), 50); // the default page is the cap too
}

TEST_F(SubmissionQueueTest, PublicPayloadDropsTheSubmitterAndKeepsTheBody)
{
    auto s = make();
    const auto out = s.submitDeck(sample(), t0);
    ASSERT_EQ(out.status, Status::Ok);
    const QString pub = SubmissionQueue::publicPayload(all().first().payloadJson);
    const QJsonObject o = QJsonDocument::fromJson(pub.toUtf8()).object();
    EXPECT_FALSE(o.contains("submitter"));
    EXPECT_FALSE(pub.contains("alice"));
    EXPECT_EQ(o["id"].toString(), out.itemId);
    EXPECT_TRUE(o.contains("decklist"));
    EXPECT_TRUE(SubmissionQueue::publicPayload("not json").isEmpty());
    const QJsonObject withPii = QJsonDocument::fromJson(
        SubmissionQueue::publicPayload(R"({"ip":"1.2.3.4","email":"a@b.c","account_id":7,"title":"x"})").toUtf8()).object();
    EXPECT_EQ(withPii.keys(), QStringList{"title"});
}

TEST_F(SubmissionQueueTest, ListRequestsAreLimitedPerSession)
{
    SubmissionsConfig cfg;
    cfg.maxListsPerMinute = 3;
    SubmissionQueue q(cfg, "Servatrice-test", store);
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(q.allowList("a", t0.addSecs(i)));
    }
    EXPECT_FALSE(q.allowList("a", t0.addSecs(3)));
    EXPECT_TRUE(q.allowList("b", t0.addSecs(3))); // another session is independent
    EXPECT_TRUE(q.allowList("a", t0.addSecs(61))); // the window moved on
    EXPECT_EQ(SubmissionsConfig().maxListsPerMinute, 30); // on by default, no ini needed
    cfg.maxListsPerMinute = 0;
    SubmissionQueue unlimited(cfg, "Servatrice-test", store);
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(unlimited.allowList("a", t0));
    }
}

TEST_F(SubmissionQueueTest, AnonIpRateLimitsAreIndependentPerAddress)
{
    SubmissionsConfig cfg;
    cfg.maxListsPerMinute = 2;
    SubmissionQueue q(cfg, "Servatrice-test", store);
    EXPECT_TRUE(q.allowList("anon:1.2.3.4", t0));
    EXPECT_TRUE(q.allowList("anon:1.2.3.4", t0.addSecs(1)));
    EXPECT_FALSE(q.allowList("anon:1.2.3.4", t0.addSecs(2)));
    EXPECT_TRUE(q.allowList("anon:5.6.7.8", t0.addSecs(2)));
    EXPECT_TRUE(q.allowList("anon:1.2.3.4", t0.addSecs(61)));
}

TEST_F(SubmissionQueueTest, AckMarksHandledRecordsWhoAndIsIdempotent)
{
    auto s = make(0);
    const auto a = s.submitDeck(sample(1), t0);
    const auto b = s.submitIssue(issue(), t0);
    const auto first = s.acknowledge({a.itemId, "no-such-id", "../evil", a.itemId, ""}, "Mod One", t0.addSecs(60));
    EXPECT_EQ(first.acked, 1);
    EXPECT_EQ(first.ignored, 4); // unknown, malformed, repeated, empty
    EXPECT_EQ(s.list().total, 1);
    EXPECT_EQ(s.list().items[0].id, b.itemId);

    const auto again = s.acknowledge({a.itemId}, "Someone Else", t0.addSecs(120));
    EXPECT_EQ(again.acked, 0);
    EXPECT_EQ(again.ignored, 1);
    SubmissionFilter f;
    f.status = SubmissionFilter::Status::Handled;
    const auto handled = s.list(f);
    ASSERT_EQ(handled.items.size(), 1);
    EXPECT_EQ(handled.items[0].handledBy, "Mod One"); // the first ack wins
    EXPECT_EQ(handled.items[0].handledAt, t0.addSecs(60).toSecsSinceEpoch());
}

TEST_F(SubmissionQueueTest, GapReportsAreListedAckedCappedAndNotRateLimited)
{
    SubmissionsConfig cfg;
    cfg.maxPerDay = 1;
    cfg.maxPendingGaps = 3;
    SubmissionQueue q(cfg, "Servatrice-test", store);
    QJsonObject payload{{"game_key", "k"}, {"id", "attacker"}, {"kind", "priority_deck"}};
    QStringList ids;
    for (int i = 0; i < 5; ++i) {
        const auto o = q.enqueueGap(payload, t0.addSecs(i));
        ASSERT_EQ(o.status, Status::Ok);
        ASSERT_TRUE(o.itemId.startsWith("gap-"));
        ids << o.itemId;
    }
    SubmissionFilter f;
    f.kind = SubmissionKind::GapReport;
    const auto list = q.list(f);
    ASSERT_EQ(list.items.size(), 3);
    EXPECT_EQ(list.items[0].id, ids[2]); // the two oldest were dropped
    EXPECT_EQ(list.items[2].id, ids[4]);
    EXPECT_EQ(readJson(ids[4])["kind"].toString(), "gap_report"); // payload cannot overwrite the queue's fields
    EXPECT_EQ(q.submitIssue(issue(), t0).status, Status::Ok); // other kinds are untouched by the cap
    EXPECT_EQ(q.list().total, 4);
    EXPECT_EQ(q.acknowledge({ids[4]}, "mod").acked, 1);
    EXPECT_EQ(q.enqueueGap(QJsonObject(), t0).status, Status::Invalid);
    cfg.maxPendingGaps = 0;
    EXPECT_EQ(SubmissionQueue(cfg, "v", store).enqueueGap(payload, t0).status, Status::Invalid);
}

TEST(SubmissionAccessTest, OnlyModeratorsAndAdminsMayAcknowledge)
{
    EXPECT_FALSE(SubmissionQueue::canManage(0));
    EXPECT_FALSE(SubmissionQueue::canManage(ServerInfo_User::IsNothing));
    EXPECT_FALSE(SubmissionQueue::canManage(ServerInfo_User::IsRegistered));
    EXPECT_TRUE(SubmissionQueue::canManage(ServerInfo_User::IsModerator));
    EXPECT_TRUE(SubmissionQueue::canManage(ServerInfo_User::IsModerator | ServerInfo_User::IsRegistered));
    EXPECT_TRUE(SubmissionQueue::canManage(ServerInfo_User::IsAdmin));
    EXPECT_TRUE(SubmissionQueue::canManage(ServerInfo_User::IsAdmin | ServerInfo_User::IsModerator));
}

TEST(SubmissionsConfigTest, DefaultsAndExplicitValues)
{
    auto get = [](const QMap<QString, QVariant> &m) {
        return [m](const QString &k, const QVariant &d) { return m.value(k, d); };
    };
    const auto def = SubmissionsConfig::fromSettings(get({}));
    EXPECT_EQ(def.maxPerDay, 5);
    EXPECT_EQ(def.maxPendingGaps, 2000);
    const auto set = SubmissionsConfig::fromSettings(get({{"submissions/max_per_day", 9}, {"submissions/max_pending_gaps", 7}}));
    EXPECT_EQ(set.maxPerDay, 9);
    EXPECT_EQ(set.maxPendingGaps, 7);
    EXPECT_EQ(SubmissionsConfig::fromSettings(get({{"submissions/max_per_day", -3}})).maxPerDay, 0);
}

// ---- SQL backend ------------------------------------------------------------------------------------------

TEST(SqlSubmissionStoreTest, TableNameAndDdl)
{
    EXPECT_EQ(SqlSubmissionStore::tableName("cockatrice"), "cockatrice_submissions");
    EXPECT_EQ(SqlSubmissionStore::tableName("my_pre1"), "my_pre1_submissions");
    EXPECT_EQ(SqlSubmissionStore::tableName("bad; drop table x"), "cockatrice_submissions");
    const QString ddl = SqlSubmissionStore::createStatements("cockatrice_submissions").join(";\n");
    for (const char *column : {"id VARCHAR", "kind VARCHAR", "created BIGINT", "submitter VARCHAR", "status VARCHAR",
                               "handled_by", "handled_at", "payload_json", "CREATE TABLE IF NOT EXISTS cockatrice_submissions"}) {
        EXPECT_TRUE(ddl.contains(column)) << column;
    }
}

TEST(SqlSubmissionStoreTest, SqlStrings)
{
    SqlSubmissionStore s(nullptr, "cockatrice");
    EXPECT_EQ(s.insertSql(),
              "INSERT INTO cockatrice_submissions (id, kind, created, submitter, status, payload_json) VALUES (?, ?, ?, ?, "
              "'pending', ?)");
    EXPECT_EQ(s.acknowledgeSql(),
              "UPDATE cockatrice_submissions SET status = 'handled', handled_by = ?, handled_at = ? WHERE id = ? AND "
              "status = 'pending'");
    SubmissionFilter f;
    EXPECT_EQ(s.whereSql(f), " WHERE 1 = 1 AND status = ?");
    f.kind = SubmissionKind::GapReport;
    f.status = SubmissionFilter::Status::Any;
    f.since = 5;
    f.limit = 10;
    f.offset = 20;
    EXPECT_EQ(s.whereSql(f), " WHERE 1 = 1 AND kind = ? AND created >= ?");
    EXPECT_TRUE(s.selectSql(f).endsWith("ORDER BY created ASC, id ASC LIMIT 10 OFFSET 20"));
    EXPECT_EQ(s.countSql(f), "SELECT COUNT(*) FROM cockatrice_submissions WHERE 1 = 1 AND kind = ? AND created >= ?");
    f.after = SubmissionCursor{5, "deck-1"};
    EXPECT_EQ(s.whereSql(f),
              " WHERE 1 = 1 AND kind = ? AND created >= ? AND (created > ? OR (created = ? AND id > ?))");
}

class SqliteSubmissionTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // gtest_main has no QCoreApplication, and Qt finds SQL driver plugins only through one.
        static int argc = 1;
        static char arg0[] = "submission_queue_test";
        static char *argv[] = {arg0, nullptr};
        // Heap-allocated and deliberately never destroyed: a function-local static QCoreApplication is torn down
        // during static destruction on Linux, after Qt/plugin globals are gone, and the process exits with SIGSEGV
        // even though every test passed.
        static QCoreApplication *app = new QCoreApplication(argc, argv);
        Q_UNUSED(app);
        if (!QSqlDatabase::isDriverAvailable("QSQLITE")) {
            GTEST_SKIP() << "QSQLITE driver not available in this build; plugins=" << QLibraryInfo::path(QLibraryInfo::PluginsPath).toStdString()
                         << " libs=" << QCoreApplication::libraryPaths().join(";").toStdString() << " drivers="
                         << QSqlDatabase::drivers().join(",").toStdString();
        }
        db = QSqlDatabase::addDatabase("QSQLITE", "submission-test");
        db.setDatabaseName(":memory:");
        ASSERT_TRUE(db.open());
        store = std::make_shared<SqlSubmissionStore>([this]() { return db; }, "cockatrice");
    }
    void TearDown() override
    {
        store.reset();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase("submission-test");
    }
    SubmissionQueue queue(int maxPerDay = 5, int maxGaps = 3)
    {
        SubmissionsConfig cfg;
        cfg.maxPerDay = maxPerDay;
        cfg.maxPendingGaps = maxGaps;
        return SubmissionQueue(cfg, "Servatrice-test", store);
    }
    QSqlDatabase db;
    std::shared_ptr<SqlSubmissionStore> store;
};

TEST_F(SqliteSubmissionTest, NotReadyUntilSchemaExistsAndEnsureIsRepeatable)
{
    SubmissionQueue q = queue();
    EXPECT_EQ(q.submitDeck(sample(), t0).status, Status::NotConfigured);
    EXPECT_TRUE(store->ensureSchema());
    EXPECT_TRUE(store->ensureSchema()); // CREATE TABLE IF NOT EXISTS
    EXPECT_EQ(q.submitDeck(sample(), t0).status, Status::Ok);
}

TEST_F(SqliteSubmissionTest, FailedSchemaStaysNotReady)
{
    {
        QSqlDatabase closed = QSqlDatabase::addDatabase("QSQLITE", "submission-closed"); // never opened
        SqlSubmissionStore broken([closed]() { return closed; }, "cockatrice");
        EXPECT_FALSE(broken.ensureSchema());
        EXPECT_FALSE(broken.isReady());
        SubmissionQueue q{SubmissionsConfig{}, "v", std::make_shared<NotReadyStore>()};
        EXPECT_EQ(q.submitIssue(issue(), t0).status, Status::NotConfigured);
    }
    QSqlDatabase::removeDatabase("submission-closed");
}

TEST_F(SqliteSubmissionTest, StoreListFilterAckAndLimitsEndToEnd)
{
    ASSERT_TRUE(store->ensureSchema());
    SubmissionQueue q = queue(2);
    const auto d1 = q.submitDeck(sample(1), t0);
    const auto d2 = q.submitDeck(sample(2), t0.addSecs(1));
    ASSERT_EQ(d1.status, Status::Ok);
    ASSERT_EQ(d2.status, Status::Ok);
    EXPECT_EQ(q.submitDeck(sample(3), t0.addSecs(2)).status, Status::RateLimited); // 2 per day
    EXPECT_EQ(q.submitDeck(sample(1), t0.addSecs(3)).status, Status::RateLimited);
    EXPECT_EQ(q.submitIssue(issue(), t0).status, Status::Ok); // reports are not limited

    SubmissionList list = q.list();
    ASSERT_EQ(list.items.size(), 3);
    EXPECT_EQ(list.items[0].id, d1.itemId);
    EXPECT_EQ(list.items[0].submitter, "alice");
    const QJsonObject deck = QJsonDocument::fromJson(list.items[0].payloadJson.toUtf8()).object();
    EXPECT_EQ(deck["deck_name"].toString(), "Brago Flicker");

    // A duplicate of a pending deck is refused until it is handled.
    auto other = sample(1);
    other.userName = "bob";
    EXPECT_EQ(q.submitDeck(other, t0.addSecs(4)).status, Status::Invalid);

    EXPECT_EQ(q.acknowledge({d1.itemId, d1.itemId, "nope"}, "mod", t0.addSecs(100)).acked, 1);
    EXPECT_EQ(q.acknowledge({d1.itemId}, "mod2", t0.addSecs(200)).acked, 0);
    EXPECT_EQ(q.submitDeck(other, t0.addSecs(5)).status, Status::Ok);

    SubmissionFilter f;
    f.status = SubmissionFilter::Status::Handled;
    list = q.list(f);
    ASSERT_EQ(list.items.size(), 1);
    EXPECT_EQ(list.items[0].handledBy, "mod");
    EXPECT_EQ(list.items[0].handledAt, t0.addSecs(100).toSecsSinceEpoch());

    f = SubmissionFilter();
    f.kind = SubmissionKind::IssueReport;
    EXPECT_EQ(q.list(f).total, 1);
    f = SubmissionFilter();
    f.limit = 1;
    f.offset = 1;
    list = q.list(f);
    EXPECT_EQ(list.items.size(), 1);
    EXPECT_EQ(list.total, 3);
    EXPECT_EQ(list.more, 1);
    f = SubmissionFilter();
    f.since = t0.addSecs(2).toSecsSinceEpoch();
    EXPECT_EQ(q.list(f).total, 1); // only the second d1 deck (+5) is pending and new enough
}

TEST_F(SqliteSubmissionTest, GapCapDropsOldestPending)
{
    ASSERT_TRUE(store->ensureSchema());
    SubmissionQueue q = queue(1, 3);
    QStringList ids;
    for (int i = 0; i < 5; ++i) {
        const auto o = q.enqueueGap(QJsonObject{{"game_key", "k"}}, t0.addSecs(i));
        ASSERT_EQ(o.status, Status::Ok);
        ids << o.itemId;
    }
    EXPECT_EQ(q.submitIssue(issue(), t0).status, Status::Ok);
    SubmissionFilter f;
    f.kind = SubmissionKind::GapReport;
    const auto gaps = q.list(f);
    ASSERT_EQ(gaps.items.size(), 3);
    EXPECT_EQ(gaps.items[0].id, ids[2]);
    EXPECT_EQ(q.list().total, 4);
}

TEST_F(SubmissionQueueTest, CursorFormatAndParseValidation)
{
    const QString cursor = formatSubmissionCursor(1796000000, "deck-20261206T120000Z-1a2b3c4d");
    EXPECT_EQ(cursor, "1796000000:deck-20261206T120000Z-1a2b3c4d");
    const auto parsed = parseSubmissionCursor(cursor);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->created, 1796000000);
    EXPECT_EQ(parsed->id, "deck-20261206T120000Z-1a2b3c4d");

    for (const char *bad : {"", "1796000000", ":deck-1", "1796000000:", "-5:deck-1", " 10:deck-1",
                            "10:deck-1 ", "abc:deck-1", "9999999999:deck-1", "10:../evil", "10:a:b"}) {
        EXPECT_FALSE(parseSubmissionCursor(QString::fromLatin1(bad)).has_value()) << bad;
    }
}

TEST_F(SubmissionQueueTest, MemoryStoreCursorFetchesStrictlyUnseenWithoutDroppingSameSecondItems)
{
    auto q = make(0);
    const auto d1 = q.submitDeck(sample(1), t0);
    const auto d2 = q.submitDeck(sample(2), t0);
    const auto d3 = q.submitDeck(sample(3), t0);
    const auto i1 = q.submitIssue(issue(), t0.addSecs(1));
    ASSERT_EQ(d1.status, Status::Ok);
    ASSERT_EQ(d2.status, Status::Ok);
    ASSERT_EQ(d3.status, Status::Ok);
    ASSERT_EQ(i1.status, Status::Ok);

    QStringList seenIds;
    std::optional<SubmissionCursor> cursor;
    for (int step = 0; step < 4; ++step) {
        SubmissionFilter f;
        f.limit = 1;
        f.after = cursor;
        const SubmissionList page = q.list(f);
        ASSERT_EQ(page.items.size(), 1);
        seenIds << page.items.first().id;
        cursor = parseSubmissionCursor(formatSubmissionCursor(page.items.first()));
        ASSERT_TRUE(cursor.has_value());
    }
    EXPECT_EQ(seenIds.size(), 4);
    EXPECT_EQ(QSet<QString>(seenIds.cbegin(), seenIds.cend()).size(), 4);

    // Caught up: polling with the last cursor returns nothing.
    SubmissionFilter doneFilter;
    doneFilter.after = cursor;
    const SubmissionList empty = q.list(doneFilter);
    EXPECT_TRUE(empty.items.isEmpty());
    EXPECT_EQ(empty.total, 0);
    EXPECT_EQ(empty.more, 0);

    // Acknowledging an older item and adding a new one yields only the new item.
    ASSERT_EQ(q.acknowledge({seenIds.first()}, "mod", t0.addSecs(5)).acked, 1);
    const auto d4 = q.submitDeck(sample(4), t0.addSecs(10));
    ASSERT_EQ(d4.status, Status::Ok);
    const SubmissionList next = q.list(doneFilter);
    ASSERT_EQ(next.items.size(), 1);
    EXPECT_EQ(next.items.first().id, d4.itemId);
}

TEST_F(SqliteSubmissionTest, CursorIncrementalFetchAcrossSameSecondAndFilters)
{
    ASSERT_TRUE(store->ensureSchema());
    SubmissionQueue q = queue(0, 10);
    const auto d1 = q.submitDeck(sample(1), t0);
    const auto d2 = q.submitDeck(sample(2), t0);
    const auto i1 = q.submitIssue(issue(), t0);
    const auto g1 = q.enqueueGap(QJsonObject{{"card", "Sol Ring"}}, t0.addSecs(1));
    ASSERT_EQ(d1.status, Status::Ok);
    ASSERT_EQ(d2.status, Status::Ok);
    ASSERT_EQ(i1.status, Status::Ok);
    ASSERT_EQ(g1.status, Status::Ok);

    // Incremental fetch across all kinds one item at a time.
    QStringList seenIds;
    std::optional<SubmissionCursor> cursor;
    for (int step = 0; step < 4; ++step) {
        SubmissionFilter f;
        f.limit = 1;
        f.after = cursor;
        const SubmissionList page = q.list(f);
        ASSERT_EQ(page.items.size(), 1);
        EXPECT_EQ(page.total, 4 - step);
        EXPECT_EQ(page.more, 3 - step);
        seenIds << page.items.first().id;
        cursor = parseSubmissionCursor(formatSubmissionCursor(page.items.first()));
        ASSERT_TRUE(cursor.has_value());
    }
    EXPECT_EQ(QSet<QString>(seenIds.cbegin(), seenIds.cend()).size(), 4);

    // Caught up: empty page.
    SubmissionFilter poll;
    poll.after = cursor;
    const SubmissionList caughtUp = q.list(poll);
    EXPECT_TRUE(caughtUp.items.isEmpty());
    EXPECT_EQ(caughtUp.total, 0);
    EXPECT_EQ(caughtUp.more, 0);

    // New item of filtered kind arrives later; kind + after returns only that item.
    const auto i2 = q.submitIssue(issue(), t0.addSecs(5));
    ASSERT_EQ(i2.status, Status::Ok);
    poll.kind = SubmissionKind::IssueReport;
    const SubmissionList newIssue = q.list(poll);
    ASSERT_EQ(newIssue.items.size(), 1);
    EXPECT_EQ(newIssue.items.first().id, i2.itemId);

    // Acknowledged filter also respects after cursor.
    ASSERT_EQ(q.acknowledge({i1.itemId, i2.itemId}, "mod", t0.addSecs(6)).acked, 2);
    SubmissionFilter handledAfter;
    handledAfter.status = SubmissionFilter::Status::Handled;
    handledAfter.kind = SubmissionKind::IssueReport;
    handledAfter.after = SubmissionCursor{t0.toSecsSinceEpoch(), i1.itemId};
    const SubmissionList handledList = q.list(handledAfter);
    ASSERT_EQ(handledList.items.size(), 1);
    EXPECT_EQ(handledList.items.first().id, i2.itemId);
}

} // namespace

