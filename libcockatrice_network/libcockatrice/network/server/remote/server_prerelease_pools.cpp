#include "server_prerelease_pools.h"

#include <QMutexLocker>

void Server_PrereleasePools::registerEvent(int eventId, const QString &hostName, const QString &code)
{
    QMutexLocker locker(&mutex);
    events[eventId].host = hostName;
    events[eventId].code = code;
}

void Server_PrereleasePools::unregisterEvent(int eventId)
{
    QMutexLocker locker(&mutex);
    events.remove(eventId);
}

bool Server_PrereleasePools::hasEvent(int eventId) const
{
    QMutexLocker locker(&mutex);
    return events.contains(eventId);
}

QString Server_PrereleasePools::hostOf(int eventId) const
{
    QMutexLocker locker(&mutex);
    const auto it = events.constFind(eventId);
    return it == events.constEnd() ? QString() : it->host;
}

QString Server_PrereleasePools::codeOf(int eventId) const
{
    QMutexLocker locker(&mutex);
    const auto it = events.constFind(eventId);
    return it == events.constEnd() ? QString() : it->code;
}

bool Server_PrereleasePools::codeInUse(const QString &code) const
{
    if (code.isEmpty()) {
        return false;
    }
    QMutexLocker locker(&mutex);
    for (auto it = events.constBegin(); it != events.constEnd(); ++it) {
        if (it->code == code) {
            return true;
        }
    }
    return false;
}

QHash<QString, QHash<QString, QList<PrereleasePoolCard>>> Server_PrereleasePools::poolsByCode() const
{
    QMutexLocker locker(&mutex);
    QHash<QString, QHash<QString, QList<PrereleasePoolCard>>> out;
    for (auto it = events.constBegin(); it != events.constEnd(); ++it) {
        if (!it->code.isEmpty()) {
            out.insert(it->code, it->pools);
        }
    }
    return out;
}

void Server_PrereleasePools::restoreEvent(int eventId,
                                          const QString &hostName,
                                          const QString &code,
                                          const QHash<QString, QList<PrereleasePoolCard>> &pools,
                                          bool tradingWindow)
{
    QMutexLocker locker(&mutex);
    Event event;
    event.host = hostName;
    event.code = code;
    event.tradingWindow = tradingWindow;
    event.pools = pools;
    events.insert(eventId, event);
}

Server_PrereleasePools::Status Server_PrereleasePools::checkCards(const QList<PrereleasePoolCard> &cards, QString *why)
{
    const auto refuse = [why](const char *text) {
        if (why) {
            *why = QString::fromLatin1(text);
        }
        return Status::Invalid;
    };
    int copies = 0;
    for (const PrereleasePoolCard &card : cards) {
        if (card.name().empty()) {
            return refuse("a card has no name");
        }
        if (hasOversizedField(card)) {
            return refuse("a card's text is too long");
        }
        if (card.count() < 1) {
            return refuse("a card has a count below 1");
        }
        copies += static_cast<int>(qMin<quint32>(card.count(), kMaxPoolCopies + 1));
        if (copies > kMaxPoolCopies) {
            return refuse("the pool has more cards than any kit holds");
        }
    }
    if (copies == 0) {
        return refuse("the pool is empty");
    }
    return Status::Ok;
}

Server_PrereleasePools::Status Server_PrereleasePools::submit(int eventId,
                                                              const QString &userName,
                                                              const QList<PrereleasePoolCard> &cards,
                                                              QString *why)
{
    const Status checked = checkCards(cards, why);
    if (checked != Status::Ok) {
        return checked;
    }

    QMutexLocker locker(&mutex);
    const auto it = events.find(eventId);
    if (it == events.end()) {
        return Status::NoSuchEvent;
    }
    if (it->pools.contains(userName)) {
        return Status::AlreadySubmitted;
    }
    it->pools.insert(userName, cards);
    return Status::Ok;
}

Server_PrereleasePools::Status Server_PrereleasePools::fetch(int eventId,
                                                             const QString &callerName,
                                                             const QString &userName,
                                                             QList<PrereleasePoolCard> &out) const
{
    QMutexLocker locker(&mutex);
    const auto it = events.constFind(eventId);
    if (it == events.constEnd()) {
        return Status::NoSuchEvent;
    }
    if (userName != callerName && it->host != callerName) {
        return Status::NotHost;
    }
    const auto pool = it->pools.constFind(userName);
    if (pool == it->pools.constEnd()) {
        return Status::NoPool;
    }
    out = *pool;
    return Status::Ok;
}

Server_PrereleasePools::Status
Server_PrereleasePools::clear(int eventId, const QString &callerName, const QString &userName)
{
    QMutexLocker locker(&mutex);
    const auto it = events.find(eventId);
    if (it == events.end()) {
        return Status::NoSuchEvent;
    }
    if (it->host != callerName) {
        return Status::NotHost;
    }
    return it->pools.remove(userName) > 0 ? Status::Ok : Status::NoPool;
}

void Server_PrereleasePools::setTradingWindow(int eventId, bool open)
{
    QMutexLocker locker(&mutex);
    const auto it = events.find(eventId);
    if (it != events.end()) {
        it->tradingWindow = open;
    }
}

bool Server_PrereleasePools::tradingWindowOpen(int eventId) const
{
    QMutexLocker locker(&mutex);
    const auto it = events.constFind(eventId);
    return it != events.constEnd() && it->tradingWindow;
}

Server_PrereleasePools::Status Server_PrereleasePools::update(int eventId,
                                                              const QString &userName,
                                                              const QList<PrereleasePoolCard> &cards,
                                                              QString *why)
{
    const Status checked = checkCards(cards, why);
    if (checked != Status::Ok) {
        return checked;
    }
    QMutexLocker locker(&mutex);
    const auto it = events.find(eventId);
    if (it == events.end()) {
        return Status::NoSuchEvent;
    }
    if (!it->tradingWindow) {
        return Status::WindowClosed;
    }
    if (!it->pools.contains(userName)) {
        return Status::NoPool;
    }
    it->pools.insert(userName, cards);
    return Status::Ok;
}
