/** @file server_prerelease_pools.h
 *  @brief Prerelease event pools held by the server, one per (event, player) (webatrice#262).
 *  @ingroup Server
 */
#ifndef SERVER_PRERELEASE_POOLS_H
#define SERVER_PRERELEASE_POOLS_H

#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>
#include <libcockatrice/utility/string_limits.h>
#include <optional>

/**
 * In-memory store of prerelease event pools. An event is registered with its host when it is created (the
 * prerelease lobby, cockatrice-commander#720) and dropped when it ends, taking its pools with it. A player submits
 * a pool once per event; only the host can clear it so the player may submit again. Thread-safe.
 */
class Server_PrereleasePools
{
public:
    enum class Status
    {
        Ok,
        NoSuchEvent,
        AlreadySubmitted,
        NoPool,
        NotHost,
        Invalid,
        WindowClosed,
    };

    /** Upper bound on the copies in one pool: a Play Booster box (Commander Box League) and promos, with room. */
    static constexpr int kMaxPoolCopies = 1000;

    /** Whether a text field of @p card is longer than a name may be. */
    static bool hasOversizedField(const PrereleasePoolCard &card)
    {
        const auto tooLong = [](const std::string &field) { return field.size() > MAX_NAME_LENGTH; };
        return tooLong(card.name()) || tooLong(card.set()) || tooLong(card.collector_number()) ||
               tooLong(card.provider_id());
    }

    void registerEvent(int eventId, const QString &hostName, const QString &code = {});
    void unregisterEvent(int eventId);
    bool hasEvent(int eventId) const;
    QString hostOf(int eventId) const;
    QString codeOf(int eventId) const;
    /** Whether a live event already uses @p code (resuming it would fork one event record). */
    bool codeInUse(const QString &code) const;

    /** Every live event's pools by its resume code, for the persistence store. */
    QHash<QString, QHash<QString, QList<PrereleasePoolCard>>> poolsByCode() const;
    /** Registers @p eventId (a resumed event) with @p code and the pools kept for it. */
    void restoreEvent(int eventId,
                      const QString &hostName,
                      const QString &code,
                      const QHash<QString, QList<PrereleasePoolCard>> &pools,
                      bool tradingWindow = false);

    /** Stores @p cards as @p userName's pool; refused when the event is unknown, a pool exists or it is malformed. */
    Status submit(int eventId, const QString &userName, const QList<PrereleasePoolCard> &cards, QString *why = nullptr);
    /** @p callerName's view of @p userName's pool: their own, or anyone's for the host. */
    Status fetch(int eventId, const QString &callerName, const QString &userName, QList<PrereleasePoolCard> &out) const;
    /** Host only: forgets @p userName's pool so they can submit again. */
    Status clear(int eventId, const QString &callerName, const QString &userName);

    /** Host only: opens or closes the event's trading window. */
    void setTradingWindow(int eventId, bool open);
    bool tradingWindowOpen(int eventId) const;
    /** Replaces @p userName's pool during the trading window (traded cards may have left as well as arrived). */
    Status update(int eventId, const QString &userName, const QList<PrereleasePoolCard> &cards, QString *why = nullptr);

private:
    struct Event
    {
        QString host;
        QString code;
        bool tradingWindow = false;
        QHash<QString, QList<PrereleasePoolCard>> pools;
    };
    /** The card limits of one pool (names, counts, size); Status::Ok when it is well-formed. */
    static Status checkCards(const QList<PrereleasePoolCard> &cards, QString *why);
    mutable QMutex mutex;
    QHash<int, Event> events;
};

#endif
