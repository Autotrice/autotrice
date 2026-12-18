#include "account_listing.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>

using namespace accountlisting;

namespace
{
QVariant bound(const Query &q, const QString &name)
{
    for (const auto &binding : q.bindings) {
        if (binding.first == name) {
            return binding.second;
        }
    }
    return {};
}
} // namespace

TEST(AccountListing, DefaultsToFiftyNewestFirstWithNoFilter)
{
    const Command_ListAccounts cmd;
    const Query q = pageQuery(cmd);
    EXPECT_FALSE(q.sql.section("ON a.id = u.id", 1).contains(" WHERE ")); // only the ban subquery filters
    EXPECT_TRUE(q.sql.contains("ORDER BY u.registrationDate DESC, u.id DESC"));
    EXPECT_EQ(bound(q, ":limit").toInt(), 50);
    EXPECT_EQ(bound(q, ":offset").toULongLong(), 0u);
    EXPECT_FALSE(countQuery(cmd).sql.contains(" WHERE "));
}

TEST(AccountListing, ClampsTheLimitAndPassesTheOffset)
{
    Command_ListAccounts cmd;
    cmd.set_limit(100000);
    cmd.set_offset(400);
    EXPECT_EQ(clampedLimit(cmd), kMaxLimit);
    EXPECT_EQ(bound(pageQuery(cmd), ":offset").toULongLong(), 400u);
    cmd.set_limit(0);
    EXPECT_EQ(clampedLimit(cmd), 1);
}

TEST(AccountListing, SearchesNameAndEmailWithWildcardsMatchedLiterally)
{
    Command_ListAccounts cmd;
    cmd.set_search("  50%_off\\ ");
    const Query q = pageQuery(cmd);
    EXPECT_TRUE(q.sql.contains("(u.name LIKE :search1 OR u.email LIKE :search2)"));
    EXPECT_EQ(bound(q, ":search1").toString(), QString("%50\\%\\_off\\\\%"));
    EXPECT_EQ(bound(q, ":search2").toString(), bound(q, ":search1").toString());
    // The count uses the same filter, so paging totals agree with the page.
    const Query count = countQuery(cmd);
    EXPECT_TRUE(count.sql.contains("(u.name LIKE :search1 OR u.email LIKE :search2)"));
    EXPECT_EQ(bound(count, ":search1").toString(), bound(q, ":search1").toString());
    EXPECT_FALSE(bound(count, ":limit").isValid());
}

TEST(AccountListing, EachStatusFilterExcludesTheOthers)
{
    Command_ListAccounts cmd;
    cmd.set_status(ServerInfo_Account::PENDING_ACTIVATION);
    EXPECT_TRUE(pageQuery(cmd).sql.contains("u.disabled = 0 AND u.active = 0 AND NOT EXISTS("));
    cmd.set_status(ServerInfo_Account::NO_EMAIL);
    EXPECT_TRUE(pageQuery(cmd).sql.contains("u.disabled = 0 AND u.active = 1 AND u.email = '' AND NOT EXISTS("));
    cmd.set_status(ServerInfo_Account::ACTIVE);
    EXPECT_TRUE(pageQuery(cmd).sql.contains("u.disabled = 0 AND u.active = 1 AND u.email <> '' AND NOT EXISTS("));
    cmd.set_status(ServerInfo_Account::BANNED);
    const QString banned = countQuery(cmd).sql;
    EXPECT_TRUE(banned.contains(" WHERE u.disabled = 0 AND EXISTS(SELECT 1 FROM {prefix}_bans b"));
    EXPECT_FALSE(banned.contains("NOT EXISTS"));
    cmd.set_status(ServerInfo_Account::DISABLED);
    EXPECT_TRUE(countQuery(cmd).sql.endsWith(" WHERE u.disabled = 1"));
}

TEST(AccountListing, SortsByTheChosenKeyOnly)
{
    Command_ListAccounts cmd;
    cmd.set_sort(Command_ListAccounts::LAST_LOGIN);
    cmd.set_descending(false);
    EXPECT_TRUE(pageQuery(cmd).sql.contains("ORDER BY a.last_login IS NULL, a.last_login ASC, u.name ASC"));
    cmd.set_sort(Command_ListAccounts::NAME);
    EXPECT_TRUE(pageQuery(cmd).sql.contains("ORDER BY u.name ASC LIMIT"));
}

TEST(AccountListing, DisabledWinsThenABanThenActivationThenEmail)
{
    EXPECT_EQ(statusOf(true, "a@example.org", true, true), ServerInfo_Account::DISABLED);
    EXPECT_EQ(statusOf(false, "", false, true), ServerInfo_Account::DISABLED);
    EXPECT_EQ(statusOf(true, "a@example.org", true), ServerInfo_Account::BANNED);
    EXPECT_EQ(statusOf(false, "a@example.org", true), ServerInfo_Account::BANNED);
    EXPECT_EQ(statusOf(false, "a@example.org", false), ServerInfo_Account::PENDING_ACTIVATION);
    EXPECT_EQ(statusOf(true, "  ", false), ServerInfo_Account::NO_EMAIL);
    EXPECT_EQ(statusOf(true, "a@example.org", false), ServerInfo_Account::ACTIVE);
}

TEST(AccountListing, AdminFlagsBecomeUserLevels)
{
    const quint32 base = ServerInfo_User::IsUser | ServerInfo_User::IsRegistered;
    EXPECT_EQ(userLevelOf(0), base);
    EXPECT_EQ(userLevelOf(1), base | ServerInfo_User::IsAdmin | ServerInfo_User::IsModerator);
    EXPECT_EQ(userLevelOf(2), base | ServerInfo_User::IsModerator);
    EXPECT_EQ(userLevelOf(4 | 8), base | ServerInfo_User::IsJudge | ServerInfo_User::IsDeveloper);
}

TEST(AccountListing, OneAccountUsesTheListColumnsPlusItsId)
{
    const Query q = accountQuery("Alice");
    const Command_ListAccounts list;
    // Same columns as the list (so one row reader serves both), then the id.
    EXPECT_TRUE(q.sql.startsWith(pageQuery(list).sql.section(" FROM {prefix}_users u", 0, 0) + ", u.id FROM"));
    EXPECT_TRUE(q.sql.endsWith(" WHERE u.name = :name"));
    EXPECT_EQ(bound(q, ":name").toString(), QString("Alice"));
}

TEST(AccountListing, DecksAndReplaysAreScopedToTheAccount)
{
    const Query decks = decksQuery(42);
    EXPECT_TRUE(decks.sql.contains("WHERE id_user = :id_user ORDER BY upload_time DESC, id DESC"));
    EXPECT_EQ(bound(decks, ":id_user").toInt(), 42);
    const Query replays = replayCountQuery(42);
    EXPECT_TRUE(replays.sql.contains("FROM {prefix}_replays_access WHERE id_player = :id_player"));
    EXPECT_EQ(bound(replays, ":id_player").toInt(), 42);
}

TEST(AccountListing, ClampsTheSessionLimit)
{
    Command_GetAccountDetail cmd;
    EXPECT_EQ(clampedSessionLimit(cmd), 20);
    cmd.set_session_limit(5000);
    EXPECT_EQ(clampedSessionLimit(cmd), 100);
    cmd.set_session_limit(0);
    EXPECT_EQ(clampedSessionLimit(cmd), 1);
}

TEST(AdminLog, RecordsWhoDidWhatToWhomAndCutsLongDetails)
{
    const accountlisting::Query q = adminlog::insertQuery("andrewb", "DISABLE_ACCOUNT", "spammer", QString(400, 'x'));
    EXPECT_TRUE(
        q.sql.contains("INSERT INTO {prefix}_admin_log (created_at, admin_name, action, target_name, details)"));
    EXPECT_TRUE(q.sql.contains("VALUES (NOW(), "));
    EXPECT_EQ(bound(q, ":admin_name").toString(), QString("andrewb"));
    EXPECT_EQ(bound(q, ":action").toString(), QString("DISABLE_ACCOUNT"));
    EXPECT_EQ(bound(q, ":target_name").toString(), QString("spammer"));
    EXPECT_EQ(bound(q, ":details").toString().size(), adminlog::kMaxDetails);
}

// Listing accounts logs no target and viewing one logs no details: both must bind '' rather than NULL, since the
// columns are NOT NULL ("Column 'target_name' cannot be null" on production).
TEST(AdminLog, AMissingTargetOrDetailsIsBoundAsAnEmptyStringNotNull)
{
    const accountlisting::Query q = adminlog::insertQuery("andrewb", "LIST_ACCOUNTS", QString(), QString());
    EXPECT_FALSE(bound(q, ":target_name").isNull());
    EXPECT_FALSE(bound(q, ":target_name").toString().isNull());
    EXPECT_EQ(bound(q, ":target_name").toString(), QString(""));
    EXPECT_FALSE(bound(q, ":details").toString().isNull());
    EXPECT_EQ(bound(q, ":details").toString(), QString(""));
}

TEST(AdminLog, PagesNewestFirstAndFiltersByAccount)
{
    Command_GetAdminLog cmd;
    accountlisting::Query page = adminlog::pageQuery(cmd);
    EXPECT_FALSE(page.sql.contains("WHERE"));
    EXPECT_TRUE(page.sql.contains("ORDER BY id DESC LIMIT :limit OFFSET :offset"));
    EXPECT_EQ(bound(page, ":limit").toInt(), 50);

    cmd.set_target_name(" spammer ");
    cmd.set_limit(9999);
    cmd.set_offset(10);
    page = adminlog::pageQuery(cmd);
    EXPECT_TRUE(page.sql.contains(" WHERE target_name = :target_name ORDER BY"));
    EXPECT_EQ(bound(page, ":target_name").toString(), QString("spammer"));
    EXPECT_EQ(bound(page, ":limit").toInt(), accountlisting::kMaxLimit);
    EXPECT_EQ(bound(page, ":offset").toULongLong(), 10u);
    const accountlisting::Query count = adminlog::countQuery(cmd);
    EXPECT_TRUE(count.sql.endsWith(" WHERE target_name = :target_name"));
    EXPECT_FALSE(bound(count, ":limit").isValid());
}

TEST(AccountListing, ListRowsCarryTheDisabledFlagLast)
{
    const Command_ListAccounts cmd;
    EXPECT_TRUE(pageQuery(cmd).sql.section(" FROM {prefix}_users u", 0, 0).endsWith(", u.disabled"));
    EXPECT_TRUE(accountQuery("a").sql.contains(", u.disabled, u.id FROM"));
}
