#include "server_prerelease_store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSaveFile>

namespace
{
const QString EVENTS_KEY = QStringLiteral("events");

QJsonObject cardToJson(const PrereleasePoolCard &card)
{
    QJsonObject o;
    o.insert("name", QString::fromStdString(card.name()));
    if (!card.set().empty()) {
        o.insert("set", QString::fromStdString(card.set()));
    }
    if (!card.collector_number().empty()) {
        o.insert("number", QString::fromStdString(card.collector_number()));
    }
    if (!card.provider_id().empty()) {
        o.insert("provider", QString::fromStdString(card.provider_id()));
    }
    if (card.foil()) {
        o.insert("foil", true);
    }
    o.insert("count", static_cast<int>(card.count()));
    return o;
}

PrereleasePoolCard cardFromJson(const QJsonObject &o)
{
    PrereleasePoolCard card;
    card.set_name(o.value("name").toString().toStdString());
    card.set_set(o.value("set").toString().toStdString());
    card.set_collector_number(o.value("number").toString().toStdString());
    card.set_provider_id(o.value("provider").toString().toStdString());
    card.set_foil(o.value("foil").toBool());
    card.set_count(static_cast<quint32>(qMax(1, o.value("count").toInt(1))));
    return card;
}

QJsonObject commanderLimitedToJson(const CommanderLimitedConfig &config)
{
    QJsonObject o;
    o.insert("deckSize", config.deckSize);
    o.insert("singleton", config.singleton);
    o.insert("deckSizeIsMinimum", config.deckSizeIsMinimum);
    o.insert("maxCommanders", config.maxCommanders);
    o.insert("ignoreColorIdentity", config.ignoreColorIdentity);
    return o;
}

CommanderLimitedConfig commanderLimitedFromJson(const QJsonObject &o)
{
    CommanderLimitedConfig config;
    config.deckSize = o.value("deckSize").toInt(config.deckSize);
    config.singleton = o.value("singleton").toBool(config.singleton);
    config.deckSizeIsMinimum = o.value("deckSizeIsMinimum").toBool(config.deckSizeIsMinimum);
    config.maxCommanders = o.value("maxCommanders").toInt(config.maxCommanders);
    config.ignoreColorIdentity = o.value("ignoreColorIdentity").toBool(config.ignoreColorIdentity);
    return config;
}

QJsonObject poolsToJson(const QHash<QString, QList<PrereleasePoolCard>> &pools)
{
    QJsonObject players;
    for (auto it = pools.constBegin(); it != pools.constEnd(); ++it) {
        QJsonArray cards;
        for (const PrereleasePoolCard &card : it.value()) {
            cards.append(cardToJson(card));
        }
        players.insert(it.key(), cards);
    }
    return players;
}

QHash<QString, QList<PrereleasePoolCard>> poolsFromJson(const QJsonObject &players)
{
    QHash<QString, QList<PrereleasePoolCard>> pools;
    for (auto it = players.constBegin(); it != players.constEnd(); ++it) {
        QList<PrereleasePoolCard> cards;
        for (const QJsonValue &v : it.value().toArray()) {
            const QJsonObject o = v.toObject();
            if (!o.value("name").toString().isEmpty()) {
                cards.append(cardFromJson(o));
            }
        }
        pools.insert(it.key(), cards);
    }
    return pools;
}
} // namespace

Server_PrereleaseStore::Server_PrereleaseStore(QString _filePath) : filePath(std::move(_filePath))
{
}

void Server_PrereleaseStore::setPath(const QString &_filePath)
{
    QMutexLocker locker(&mutex);
    filePath = _filePath;
    loaded = false;
    events.clear();
}

QString Server_PrereleaseStore::path() const
{
    QMutexLocker locker(&mutex);
    return filePath;
}

void Server_PrereleaseStore::loadLocked() const
{
    if (loaded) {
        return;
    }
    loaded = true;
    if (filePath.isEmpty()) {
        return;
    }
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject saved = root.value(EVENTS_KEY).toObject();
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        const QJsonObject o = it.value().toObject();
        SavedEvent event;
        event.code = it.key();
        event.host = o.value("host").toString();
        event.commanderSealed = o.value("commanderSealed").toBool();
        event.commanderLimited = commanderLimitedFromJson(o.value("commanderLimited").toObject());
        event.rounds = o.value("rounds").toInt(3);
        event.podSize = o.value("podSize").toInt(4);
        event.roundMinutes = o.value("roundMinutes").toInt(50);
        event.pools = poolsFromJson(o.value("pools").toObject());
        event.engine = o.value("engine").toObject();
        events.insert(event.code, event);
    }
}

void Server_PrereleaseStore::writeLocked() const
{
    if (filePath.isEmpty()) {
        return;
    }
    QJsonObject saved;
    for (auto it = events.constBegin(); it != events.constEnd(); ++it) {
        QJsonObject o;
        o.insert("host", it->host);
        if (it->commanderSealed) {
            o.insert("commanderSealed", true);
        }
        o.insert("commanderLimited", commanderLimitedToJson(it->commanderLimited));
        o.insert("rounds", it->rounds);
        o.insert("podSize", it->podSize);
        o.insert("roundMinutes", it->roundMinutes);
        o.insert("pools", poolsToJson(it->pools));
        o.insert("engine", it->engine);
        saved.insert(it.key(), o);
    }
    QJsonObject root;
    root.insert(EVENTS_KEY, saved);

    const QFileInfo info(filePath);
    QDir().mkpath(info.absolutePath());
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.commit();
}

bool Server_PrereleaseStore::contains(const QString &code) const
{
    QMutexLocker locker(&mutex);
    loadLocked();
    return events.contains(code);
}

Server_PrereleaseStore::SavedEvent Server_PrereleaseStore::get(const QString &code) const
{
    QMutexLocker locker(&mutex);
    loadLocked();
    return events.value(code);
}

void Server_PrereleaseStore::save(const SavedEvent &event)
{
    if (event.code.isEmpty()) {
        return;
    }
    QMutexLocker locker(&mutex);
    loadLocked();
    events.insert(event.code, event);
    writeLocked();
}

void Server_PrereleaseStore::savePools(const QString &code, const QHash<QString, QList<PrereleasePoolCard>> &pools)
{
    if (code.isEmpty()) {
        return;
    }
    QMutexLocker locker(&mutex);
    loadLocked();
    events[code].code = code;
    events[code].pools = pools;
    writeLocked();
}

QString Server_PrereleaseStore::generateCode()
{
    static const QString alphabet = QStringLiteral("ABCDEFGHJKLMNPQRSTUVWXYZ23456789");
    QString code;
    for (int i = 0; i < 6; ++i) {
        code.append(alphabet.at(static_cast<int>(QRandomGenerator::global()->bounded(alphabet.size()))));
    }
    return code;
}
