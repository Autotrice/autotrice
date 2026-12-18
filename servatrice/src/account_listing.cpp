#include "account_listing.h"

#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>

namespace accountlisting
{
namespace
{
// The account's latest name ban is permanent or has not run out yet: the same
// rule checkUserIsNameBanned applies at login.
const QString kBanned =
    QStringLiteral("EXISTS(SELECT 1 FROM {prefix}_bans b WHERE b.user_name = u.name"
                   " AND b.time_from = (SELECT MAX(c.time_from) FROM {prefix}_bans c WHERE c.user_name = u.name)"
                   " AND (b.minutes = 0 OR DATE_ADD(b.time_from, INTERVAL b.minutes MINUTE) > NOW()))");

// The columns pageQuery and accountQuery share, in the order the row readers expect.
QString accountColumns()
{
    return QStringLiteral("SELECT u.name, u.email, u.active, UNIX_TIMESTAMP(u.registrationDate),"
                          " UNIX_TIMESTAMP(a.last_login), u.admin,"
                          " (SELECT COUNT(*) FROM {prefix}_decklist_files d WHERE d.id_user = u.id), ") +
           kBanned + QStringLiteral(", u.disabled");
}

const QString kAccountTables =
    QStringLiteral(" FROM {prefix}_users u LEFT JOIN {prefix}_user_analytics a ON a.id = u.id");

QString whereClause(const Command_ListAccounts &cmd, QList<QPair<QString, QVariant>> &bindings)
{
    QStringList conditions;
    const QString search = QString::fromStdString(cmd.search()).trimmed();
    if (!search.isEmpty()) {
        // Two placeholders: Qt's MySQL driver binds positionally, so one name can't be reused.
        conditions << QStringLiteral("(u.name LIKE :search1 OR u.email LIKE :search2)");
        bindings << qMakePair(QStringLiteral(":search1"), QVariant(likePattern(search)))
                 << qMakePair(QStringLiteral(":search2"), QVariant(likePattern(search)));
    }
    if (cmd.has_status()) {
        switch (cmd.status()) {
            case ServerInfo_Account::DISABLED:
                conditions << QStringLiteral("u.disabled = 1");
                break;
            case ServerInfo_Account::BANNED:
                conditions << QStringLiteral("u.disabled = 0 AND ") + kBanned;
                break;
            case ServerInfo_Account::PENDING_ACTIVATION:
                conditions << QStringLiteral("u.disabled = 0 AND u.active = 0 AND NOT ") + kBanned;
                break;
            case ServerInfo_Account::NO_EMAIL:
                conditions << QStringLiteral("u.disabled = 0 AND u.active = 1 AND u.email = '' AND NOT ") + kBanned;
                break;
            case ServerInfo_Account::ACTIVE:
                conditions << QStringLiteral("u.disabled = 0 AND u.active = 1 AND u.email <> '' AND NOT ") + kBanned;
                break;
        }
    }
    return conditions.isEmpty() ? QString() : QStringLiteral(" WHERE ") + conditions.join(QStringLiteral(" AND "));
}

QString orderClause(const Command_ListAccounts &cmd)
{
    const QString direction = cmd.descending() ? QStringLiteral("DESC") : QStringLiteral("ASC");
    switch (cmd.sort()) {
        case Command_ListAccounts::LAST_LOGIN:
            // Never-logged-in accounts last either way, then by name for a stable order.
            return QStringLiteral(" ORDER BY a.last_login IS NULL, a.last_login %1, u.name ASC").arg(direction);
        case Command_ListAccounts::NAME:
            return QStringLiteral(" ORDER BY u.name %1").arg(direction);
        case Command_ListAccounts::REGISTRATION_DATE:
        default:
            return QStringLiteral(" ORDER BY u.registrationDate %1, u.id %1").arg(direction);
    }
}
} // namespace

int clampedLimit(const Command_ListAccounts &cmd)
{
    const int limit = cmd.has_limit() ? static_cast<int>(qMin<quint32>(cmd.limit(), kMaxLimit)) : kDefaultLimit;
    return qMax(1, limit);
}

QString likePattern(const QString &search)
{
    QString escaped = search;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    escaped.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return QLatin1Char('%') + escaped + QLatin1Char('%');
}

Query pageQuery(const Command_ListAccounts &cmd)
{
    Query q;
    q.sql = accountColumns() + kAccountTables + whereClause(cmd, q.bindings) + orderClause(cmd) +
            QStringLiteral(" LIMIT :limit OFFSET :offset");
    q.bindings << qMakePair(QStringLiteral(":limit"), QVariant(clampedLimit(cmd)))
               << qMakePair(QStringLiteral(":offset"), QVariant(static_cast<qulonglong>(cmd.offset())));
    return q;
}

Query countQuery(const Command_ListAccounts &cmd)
{
    Query q;
    q.sql = QStringLiteral("SELECT COUNT(*) FROM {prefix}_users u") + whereClause(cmd, q.bindings);
    return q;
}

Query accountQuery(const QString &userName)
{
    Query q;
    q.sql = accountColumns() + QStringLiteral(", u.id") + kAccountTables + QStringLiteral(" WHERE u.name = :name");
    q.bindings << qMakePair(QStringLiteral(":name"), QVariant(userName));
    return q;
}

Query decksQuery(int userId)
{
    Query q;
    q.sql = QStringLiteral("SELECT id, name, UNIX_TIMESTAMP(upload_time), is_public FROM {prefix}_decklist_files"
                           " WHERE id_user = :id_user ORDER BY upload_time DESC, id DESC");
    q.bindings << qMakePair(QStringLiteral(":id_user"), QVariant(userId));
    return q;
}

Query replayCountQuery(int userId)
{
    Query q;
    q.sql = QStringLiteral("SELECT COUNT(*) FROM {prefix}_replays_access WHERE id_player = :id_player");
    q.bindings << qMakePair(QStringLiteral(":id_player"), QVariant(userId));
    return q;
}

int clampedSessionLimit(const Command_GetAccountDetail &cmd)
{
    return qBound(1, static_cast<int>(qMin<quint32>(cmd.session_limit(), 100)), 100);
}

ServerInfo_Account::Status statusOf(bool active, const QString &email, bool banned, bool disabled)
{
    if (disabled) {
        return ServerInfo_Account::DISABLED;
    }
    if (banned) {
        return ServerInfo_Account::BANNED;
    }
    if (!active) {
        return ServerInfo_Account::PENDING_ACTIVATION;
    }
    return email.trimmed().isEmpty() ? ServerInfo_Account::NO_EMAIL : ServerInfo_Account::ACTIVE;
}

quint32 userLevelOf(int adminFlags)
{
    quint32 level = ServerInfo_User::IsUser | ServerInfo_User::IsRegistered;
    if (adminFlags & 1) {
        level |= ServerInfo_User::IsAdmin | ServerInfo_User::IsModerator;
    } else if (adminFlags & 2) {
        level |= ServerInfo_User::IsModerator;
    }
    if (adminFlags & 4) {
        level |= ServerInfo_User::IsJudge;
    }
    if (adminFlags & 8) {
        level |= ServerInfo_User::IsDeveloper;
    }
    return level;
}
} // namespace accountlisting

namespace adminlog
{
namespace
{
QString whereClause(const Command_GetAdminLog &cmd, QList<QPair<QString, QVariant>> &bindings)
{
    const QString target = QString::fromStdString(cmd.target_name()).trimmed();
    if (target.isEmpty()) {
        return {};
    }
    bindings << qMakePair(QStringLiteral(":target_name"), QVariant(target));
    return QStringLiteral(" WHERE target_name = :target_name");
}
} // namespace

accountlisting::Query
insertQuery(const QString &adminName, const QString &action, const QString &targetName, const QString &details)
{
    accountlisting::Query q;
    q.sql = QStringLiteral("INSERT INTO {prefix}_admin_log (created_at, admin_name, action, target_name, details)"
                           " VALUES (NOW(), :admin_name, :action, :target_name, :details)");
    // An empty QString can be null, and QMYSQL binds a null QString as SQL NULL, which these NOT NULL columns refuse
    // (an admin action with no target or no details, such as listing accounts). Bind an empty string instead.
    const auto text = [](const QString &value) { return QVariant(value.isNull() ? QStringLiteral("") : value); };
    q.bindings << qMakePair(QStringLiteral(":admin_name"), text(adminName))
               << qMakePair(QStringLiteral(":action"), text(action))
               << qMakePair(QStringLiteral(":target_name"), text(targetName))
               << qMakePair(QStringLiteral(":details"), text(details.left(kMaxDetails)));
    return q;
}

accountlisting::Query pageQuery(const Command_GetAdminLog &cmd)
{
    accountlisting::Query q;
    q.sql = QStringLiteral("SELECT id, UNIX_TIMESTAMP(created_at), admin_name, action, target_name, details"
                           " FROM {prefix}_admin_log") +
            whereClause(cmd, q.bindings) + QStringLiteral(" ORDER BY id DESC LIMIT :limit OFFSET :offset");
    const int limit = cmd.has_limit() ? static_cast<int>(qMin<quint32>(cmd.limit(), accountlisting::kMaxLimit))
                                      : accountlisting::kDefaultLimit;
    q.bindings << qMakePair(QStringLiteral(":limit"), QVariant(qMax(1, limit)))
               << qMakePair(QStringLiteral(":offset"), QVariant(static_cast<qulonglong>(cmd.offset())));
    return q;
}

accountlisting::Query countQuery(const Command_GetAdminLog &cmd)
{
    accountlisting::Query q;
    q.sql = QStringLiteral("SELECT COUNT(*) FROM {prefix}_admin_log") + whereClause(cmd, q.bindings);
    return q;
}
} // namespace adminlog
