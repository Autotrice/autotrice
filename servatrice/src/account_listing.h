#ifndef ACCOUNT_LISTING_H
#define ACCOUNT_LISTING_H

#include <QList>
#include <QPair>
#include <QString>
#include <QVariant>
#include <libcockatrice/protocol/pb/admin_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_account.pb.h>

/**
 * The SQL behind the admin account list (Command_ListAccounts), kept apart from
 * the database so the query text, its bound values and the paging limits can be
 * tested without MySQL.
 */
namespace accountlisting
{
constexpr int kDefaultLimit = 50;
constexpr int kMaxLimit = 200;

struct Query
{
    QString sql;                              ///< with a {prefix} placeholder for the table prefix
    QList<QPair<QString, QVariant>> bindings; ///< placeholder → value
};

/// The command's limit, clamped to 1..kMaxLimit.
int clampedLimit(const Command_ListAccounts &cmd);

/// Escapes LIKE wildcards in a search so it matches literally, and wraps it in %…%.
QString likePattern(const QString &search);

/// One page of accounts. Columns: name, email, active, registration (unix secs),
/// last login (unix secs or NULL), admin flags, deck count, banned (0/1), disabled (0/1).
Query pageQuery(const Command_ListAccounts &cmd);

/// How many accounts match the command's search and status, ignoring paging.
Query countQuery(const Command_ListAccounts &cmd);

/// One account by exact name, with the same columns as pageQuery, plus the user id last.
Query accountQuery(const QString &userName);

/// An account's decks, newest first. Columns: id, name, upload time (unix secs), is_public.
Query decksQuery(int userId);

/// How many replays an account can open.
Query replayCountQuery(int userId);

/// The detail command's session limit, clamped to 1..100.
int clampedSessionLimit(const Command_GetAccountDetail &cmd);

/// An account's state, from its row. Disabled wins, then a ban, then activation, then the e-mail.
ServerInfo_Account::Status statusOf(bool active, const QString &email, bool banned, bool disabled = false);

/// The ServerInfo_User level bits for the users table's admin bitfield.
quint32 userLevelOf(int adminFlags);
} // namespace accountlisting

/**
 * The admin log: one row for every admin view of, or action on, an account.
 */
namespace adminlog
{
constexpr int kMaxDetails = 255; ///< the details column's width

/// Adds an entry, stamped with the database's NOW(). Details longer than the column are cut.
accountlisting::Query
insertQuery(const QString &adminName, const QString &action, const QString &targetName, const QString &details);

/// A page of entries, newest first. Columns: id, time (unix secs), admin, action, target, details.
accountlisting::Query pageQuery(const Command_GetAdminLog &cmd);

/// How many entries match the command's filter, ignoring paging.
accountlisting::Query countQuery(const Command_GetAdminLog &cmd);
} // namespace adminlog

#endif
