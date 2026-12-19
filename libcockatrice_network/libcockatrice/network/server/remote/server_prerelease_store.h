/** @file server_prerelease_store.h
 *  @brief Durable prerelease event records, so an event can be resumed by its code.
 *  @ingroup Server
 */
#ifndef SERVER_PRERELEASE_STORE_H
#define SERVER_PRERELEASE_STORE_H

#include "game/game_config.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QString>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>

/**
 * Keeps one record per prerelease event (host, format settings and every submitted pool) in a single JSON file,
 * so an event can be resumed by its code after its lobby closes or the server restarts. A store without a path
 * (unit tests) keeps nothing on disk. Thread-safe; every change rewrites the file atomically.
 */
class Server_PrereleaseStore
{
public:
    struct SavedEvent
    {
        QString code;
        QString host;
        bool commanderSealed = false;
        /** The Commander limited rules of a sealed Commander event, kept so a resume validates its decks the same. */
        CommanderLimitedConfig commanderLimited;
        int rounds = 3;
        int podSize = 4;
        int roundMinutes = 50;
        QHash<QString, QList<PrereleasePoolCard>> pools;
        /** The event engine's state (pairings, results, clock), for resuming the rounds too. */
        QJsonObject engine;
    };

    explicit Server_PrereleaseStore(QString filePath = {});
    void setPath(const QString &filePath);
    QString path() const;

    bool contains(const QString &code) const;
    /** The saved event for @p code; an empty record (empty code) when there is none. */
    SavedEvent get(const QString &code) const;
    void save(const SavedEvent &event);
    /** Replaces only the pools of @p code, keeping its settings. */
    void savePools(const QString &code, const QHash<QString, QList<PrereleasePoolCard>> &pools);

    /** A fresh resume code: six upper-case letters and digits, without look-alikes (no I, O, 0, 1). */
    static QString generateCode();

private:
    mutable QMutex mutex;
    QString filePath;
    mutable QHash<QString, SavedEvent> events;
    mutable bool loaded = false;

    void loadLocked() const;
    void writeLocked() const;
};

#endif
