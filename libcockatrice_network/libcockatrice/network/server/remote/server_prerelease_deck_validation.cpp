#include "server_prerelease_deck_validation.h"

#include "game/server_game.h"
#include "game/server_player.h"
#include "server.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QHash>
#include <QMap>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/deck_list/tree/deck_list_card_node.h>
#include <libcockatrice/deck_list/tree/inner_deck_list_node.h>
#include <libcockatrice/protocol/pb/response_deck_validation.pb.h>

namespace
{
/** A card's identity for counting: the front face, case folded ("Fire // Ice" and "Fire" are the same card). */
QString cardKey(const QString &name)
{
    const int split = name.indexOf(QStringLiteral(" // "));
    return (split >= 0 ? name.left(split) : name).trimmed().toLower();
}
} // namespace

bool Server_PrereleaseDeckValidation::isBasicLand(const QString &name)
{
    static const QSet<QString> basics{"plains", "island", "swamp", "mountain", "forest", "wastes"};
    return basics.contains(cardKey(name));
}

QList<PrereleasePoolCard> Server_PrereleaseDeckValidation::poolFromDeck(const DeckList &deck)
{
    QList<PrereleasePoolCard> pool;
    QHash<QString, int> index; // printing -> its entry in pool
    for (const DecklistCardNode *node : deck.getCardNodes({DECK_ZONE_MAIN, DECK_ZONE_SIDE})) {
        if (node->getNumber() < 1) {
            continue;
        }
        const QString name = node->getName();
        const QString set = node->getCardSetShortName().trimmed();
        const QString number = node->getCardCollectorNumber().trimmed();
        const QString providerId = node->getCardProviderId().trimmed();
        const QString printing = cardKey(name) + QLatin1Char('|') + set.toLower() + QLatin1Char('|') + number;
        const auto it = index.constFind(printing);
        if (it != index.constEnd()) {
            PrereleasePoolCard &card = pool[it.value()];
            card.set_count(card.count() + static_cast<quint32>(node->getNumber()));
            continue;
        }
        PrereleasePoolCard card;
        card.set_name(name.toStdString());
        card.set_set(set.toStdString());
        card.set_collector_number(number.toStdString());
        if (!providerId.isEmpty()) {
            card.set_provider_id(providerId.toStdString());
        }
        card.set_count(static_cast<quint32>(node->getNumber()));
        index.insert(printing, pool.size());
        pool << card;
    }
    return pool;
}

QStringList
Server_PrereleaseDeckValidation::problems(const DeckList &deck, const QList<PrereleasePoolCard> &pool, bool commander)
{
    return problems(deck, pool, DeckRules{.commander = commander});
}

QStringList Server_PrereleaseDeckValidation::problems(const DeckList &deck,
                                                      const QList<PrereleasePoolCard> &pool,
                                                      const DeckRules &rules)
{
    const bool commander = rules.commander;
    QStringList out;

    QHash<QString, int> opened;      // card key -> copies in the pool
    QHash<QString, QString> display; // card key -> the pool's spelling
    QSet<QString> eventSets;         // lower-cased set codes the pool was opened from
    QSet<QString> pooledBasics;      // "name|set" of each basic the pool holds, set lower-cased, maybe empty
    for (const PrereleasePoolCard &card : pool) {
        const QString name = QString::fromStdString(card.name());
        const QString key = cardKey(name);
        opened[key] += qMax(1, static_cast<int>(card.count()));
        display.insert(key, name);
        const QString set = QString::fromStdString(card.set()).trimmed().toLower();
        if (!set.isEmpty()) {
            eventSets.insert(set);
        }
        if (isBasicLand(name)) {
            pooledBasics.insert(key + QLatin1Char('|') + set);
        }
    }

    int mainCount = 0;
    int commanderCount = 0;
    int basicCommanders = 0;
    QMap<QString, int> mainCopies; // sorted for stable messages
    QMap<QString, QString> mainNames;
    for (const DecklistCardNode *node : deck.getCardNodes({DECK_ZONE_MAIN})) {
        mainCount += node->getNumber();
        if (node->isCommander()) {
            commanderCount += node->getNumber();
            if (isBasicLand(node->getName())) {
                basicCommanders += node->getNumber();
            }
        }
        if (!isBasicLand(node->getName())) {
            mainCopies[cardKey(node->getName())] += node->getNumber();
            mainNames.insert(cardKey(node->getName()), node->getName());
        }
    }
    if (commander) {
        const bool wrongSize = rules.atLeast ? mainCount < rules.deckSize : mainCount != rules.deckSize;
        if (wrongSize) {
            out << (rules.atLeast
                        ? QStringLiteral("The main deck has %1 cards; it needs at least %2, the commander included.")
                        : QStringLiteral("The main deck has %1 cards; it needs exactly %2, the commander included."))
                       .arg(mainCount)
                       .arg(rules.deckSize);
        }
        if (commanderCount < 1 || commanderCount > rules.maxCommanders) {
            out << (rules.maxCommanders > 1
                        ? QStringLiteral("The deck needs one or two cards marked as commanders; %1 are.")
                        : QStringLiteral("Exactly one card must be marked as the commander; %1 are."))
                       .arg(commanderCount);
        }
        if (basicCommanders > 0) {
            out << QStringLiteral("A basic land can't be your commander.");
        }
        if (rules.singleton) {
            for (auto it = mainCopies.constBegin(); it != mainCopies.constEnd(); ++it) {
                if (it.value() > 1) {
                    out << QStringLiteral("%1: %2 copies in the deck; a Commander deck allows one.")
                               .arg(mainNames.value(it.key()))
                               .arg(it.value());
                }
            }
        }
    } else if (mainCount < kMinMainDeck) {
        out << QStringLiteral("The main deck has %1 cards; it needs at least %2.").arg(mainCount).arg(kMinMainDeck);
    }

    QMap<QString, int> used; // sorted for a stable message
    QMap<QString, QString> usedName;
    QSet<QString> offSetBasics;
    for (const DecklistCardNode *node : deck.getCardNodes({DECK_ZONE_MAIN, DECK_ZONE_SIDE})) {
        const QString name = node->getName();
        if (isBasicLand(name)) {
            const QString set = node->getCardSetShortName().trimmed().toLower();
            if (!eventSets.contains(set) && !pooledBasics.contains(cardKey(name) + QLatin1Char('|') + set)) {
                offSetBasics.insert(set.isEmpty() ? QStringLiteral("%1 (no set)").arg(name)
                                                  : QStringLiteral("%1 (%2)").arg(name, set.toUpper()));
            }
            continue;
        }
        const QString key = cardKey(name);
        used[key] += node->getNumber();
        usedName.insert(key, name);
    }
    for (auto it = used.constBegin(); it != used.constEnd(); ++it) {
        const int have = opened.value(it.key());
        if (have == 0) {
            out << QStringLiteral("%1 isn't in your pool.").arg(usedName.value(it.key()));
        } else if (it.value() > have) {
            out << QStringLiteral("%1: %2 copies, but your pool has %3.")
                       .arg(display.value(it.key()))
                       .arg(it.value())
                       .arg(have);
        }
    }
    QStringList basics = offSetBasics.values();
    basics.sort();
    for (const QString &basic : basics) {
        out << QStringLiteral("Basic land %1 isn't from this event's set.").arg(basic);
    }
    return out;
}

Server_PrereleaseDeckValidation::DeckRules
Server_PrereleaseDeckValidation::fromConfig(bool commander, const CommanderLimitedConfig &config)
{
    return DeckRules{
        .commander = commander,
        .singleton = config.singleton,
        .deckSize = config.deckSize,
        .atLeast = config.deckSizeIsMinimum,
        .maxCommanders = config.maxCommanders,
    };
}

Response::ResponseCode Server_PrereleaseDeckValidation::validate(Server_Game *game,
                                                                 Server_Player *player,
                                                                 DeckList *deck,
                                                                 ResponseContainer &rc)
{
    const QString userName = QString::fromStdString(player->getUserInfo()->name());
    Server_PrereleasePools &pools = game->getRoom()->getServer()->getPrereleasePools();
    QList<PrereleasePoolCard> pool;
    auto status = pools.fetch(eventId, userName, userName, pool);
    QStringList found;
    if (status == Server_PrereleasePools::Status::NoPool) {
        // A deck built outside the event becomes the pool (webatrice#290), once it is a legal deck for itself.
        const QList<PrereleasePoolCard> adopted = poolFromDeck(*deck);
        found = problems(*deck, adopted, rules);
        if (found.isEmpty()) {
            QString why;
            status = pools.submit(eventId, userName, adopted, &why);
            if (status == Server_PrereleasePools::Status::AlreadySubmitted) {
                // Another command submitted a pool first: that one decides.
                status = pools.fetch(eventId, userName, userName, pool);
                found =
                    status == Server_PrereleasePools::Status::Ok
                        ? problems(*deck, pool, rules)
                        : QStringList{QStringLiteral("Submit your opened pool for this event before choosing a deck.")};
            } else if (status != Server_PrereleasePools::Status::Ok) {
                found << QStringLiteral("This deck can't be your event pool: %1.")
                             .arg(why.isEmpty() ? QStringLiteral("the event has ended") : why);
            }
        }
    } else if (status != Server_PrereleasePools::Status::Ok) {
        found << QStringLiteral("Submit your opened pool for this event before choosing a deck.");
    } else {
        found = problems(*deck, pool, rules);
    }
    if (found.isEmpty()) {
        return Response::RespOk;
    }
    auto *response = new Response_DeckValidation;
    for (const QString &problem : found) {
        response->add_problems(problem.toStdString());
    }
    rc.setResponseExtension(response);
    return Response::RespContextError;
}
