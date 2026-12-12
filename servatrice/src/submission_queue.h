#ifndef SUBMISSION_QUEUE_H
#define SUBMISSION_QUEUE_H

#include "ratelimiter.h"
#include "submission_store.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <functional>
#include <memory>

/// The [submissions] section of servatrice.ini. (Storage is the database table; there is no path setting.)
struct SubmissionsConfig
{
    int maxPerDay = 5;         ///< decks per account; 0 disables the limit
    int maxPendingGaps = 2000; ///< pending gap reports kept; the oldest are dropped beyond this (0 = no new ones)
    int maxListsPerMinute = 30; ///< List requests per session per minute; 0 disables the limit

    using Getter = std::function<QVariant(const QString &key, const QVariant &defaultValue)>;
    static SubmissionsConfig fromSettings(const Getter &get);
};

struct PriorityDeckInput
{
    QString deckName;
    QString commander;  ///< " + " separated; used when the banner card is empty or not in the decklist
    QString bannerCard; ///< checked first
    QString url;
    QString notes;
    QString decklist; ///< `N Card Name` lines
    QString userName;
};

struct QueuedIssueInput
{
    QString title;
    QString body;
    int gameId = -1; ///< -1 = none
    QString clientVersion;
    QString userName;
};

struct SubmissionOutcome
{
    enum class Status
    {
        Ok,
        NotConfigured,
        RateLimited,
        Invalid,
        Failed
    };
    Status status = Status::Failed;
    QString message;
    int retryAfterSeconds = 0;
    int cardLines = 0; ///< decks only, set on Ok
    QString itemId;    ///< set on Ok
};

struct SubmissionList
{
    QList<SubmissionItem> items;
    int total = 0; ///< matches ignoring paging
    int more = 0;  ///< matches after this page
};

struct SubmissionAckResult
{
    int acked = 0;
    int ignored = 0;
};

/**
 * @brief The server's queue of player submissions (priority decks, issue reports, gap reports).
 *
 * Items live in a SubmissionStore: the `cockatrice_submissions` database table in the server, memory in tests. The
 * per-account daily count lives in memory (a restart resets it), separately per kind. Without a ready store every
 * submission answers NotConfigured.
 */
class SubmissionQueue
{
public:
    static constexpr int maxDeckNameLength = 100;
    static constexpr int maxCommanderLength = 200;
    static constexpr int maxUrlLength = 300;
    static constexpr int maxNotesLength = 1000;
    static constexpr int maxCardNameLength = 100;
    static constexpr int maxCardLines = 250;
    static constexpr int maxCardCount = 99;
    static constexpr int maxTitleLength = 120;
    static constexpr int maxBodyLength = 8000;
    static constexpr int maxListLimit = 50; ///< hard cap on one page; larger requests are clamped
    static constexpr int daySeconds = 24 * 60 * 60;

    SubmissionQueue(SubmissionsConfig config, QString serverVersion, std::shared_ptr<SubmissionStore> store = nullptr);

    /// Set once at startup, before any thread uses the queue.
    void setStore(std::shared_ptr<SubmissionStore> newStore)
    {
        store = std::move(newStore);
    }
    [[nodiscard]] bool isEnabled() const
    {
        return store && store->isReady();
    }

    [[nodiscard]] const SubmissionsConfig &config() const
    {
        return cfg;
    }

    /// @p now is injectable for tests (ids, timestamps and the rate window).
    SubmissionOutcome submitDeck(const PriorityDeckInput &input,
                                 const QDateTime &now = QDateTime::currentDateTimeUtc());
    SubmissionOutcome submitIssue(const QueuedIssueInput &input,
                                  const QDateTime &now = QDateTime::currentDateTimeUtc());

    /**
     * Queues one game's gap report (@p payload is the JSON object the gap log writes). Server-generated, so there is
     * no per-account limit; instead at most config().maxPendingGaps gap items stay pending and the oldest are
     * deleted to make room.
     */
    SubmissionOutcome enqueueGap(const QJsonObject &payload, const QDateTime &now = QDateTime::currentDateTimeUtc());

    /// Items matching @p filter, oldest first. limit is clamped to 1..maxListLimit. Empty when the queue is off.
    SubmissionList list(SubmissionFilter filter = SubmissionFilter()) const;
    /// Counts one List request for @p sessionKey; false when that session is over maxListsPerMinute (nothing is
    /// recorded then). Same in-memory limiter as the submit limits.
    bool allowList(const QString &sessionKey, const QDateTime &now = QDateTime::currentDateTimeUtc());
    /// The listing without anything that identifies the submitter: the "submitter" key (and any ip/email/account
    /// keys) is removed from the stored JSON. What non-moderators are shown.
    static QString publicPayload(const QString &payloadJson);
    /// Marks each pending id handled by @p by. Unknown, malformed and already handled ids count as ignored.
    SubmissionAckResult acknowledge(const QStringList &ids, const QString &by,
                                    const QDateTime &now = QDateTime::currentDateTimeUtc());

    /// Who may acknowledge: moderators and admins (ServerInfo_User::UserLevelFlag IsModerator = 4, IsAdmin = 8).
    static constexpr bool canManage(int userLevel)
    {
        return (userLevel & (4 | 8)) != 0;
    }

    /// Removes control characters (newlines and tabs become spaces) and trims.
    static QString cleanLine(const QString &text);
    /// Like cleanLine but keeps line breaks (as \n) and tabs; for free-text bodies.
    static QString cleanText(const QString &text);
    static QString slugify(const QString &text);
    static bool isValidId(const QString &id);

private:
    SubmissionOutcome refuseIfOff() const;
    SubmissionOutcome rateLimited(const QString &limitKey, qint64 nowSecs, const QString &what) const;
    bool writeItem(const QString &id, const QJsonObject &item) const;
    QJsonObject baseItem(SubmissionKind kind, const QString &id, const QString &userName, const QDateTime &now) const;
    bool hasPendingDeckKey(const QString &deckKey) const;
    QString newId(SubmissionKind kind, const QDateTime &now) const;

    SubmissionsConfig cfg;
    QString serverVersion;
    std::shared_ptr<SubmissionStore> store;
    RateLimiter limiter;
    mutable QMutex mutex; ///< serializes duplicate check + insert and gap pruning
};

#endif
