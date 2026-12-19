/** @file server_prerelease_deck_validation.h
 *  @brief Checks a prerelease deck against the player's event pool (cockatrice-commander#722).
 *  @ingroup Server
 */
#ifndef SERVER_PRERELEASE_DECK_VALIDATION_H
#define SERVER_PRERELEASE_DECK_VALIDATION_H

#include "game/server_deck_validation_strategy.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>

/**
 * A deck may be used in a prerelease lobby or match game only when it is built from the player's submitted pool:
 * - the main deck has at least 40 cards;
 * - every card other than a basic land, in main and sideboard together, is in the pool, no more copies than opened;
 * - basic lands are unlimited, but only from the event's sets (the sets the pool was opened from), any printing,
 *   or a basic the pool itself holds (an adopted deck's set-less basics).
 * In a sealed Commander event the same checks apply with Commander limits instead: exactly 100 cards in the main
 * deck, the commander among them flagged (isCommander), one copy of every non-basic, and the commander itself from
 * the pool. The commander's legendary-creature restriction and colour identity are the client's checks: the server
 * has no card data to compute them from, so it only refuses a basic land as commander.
 * A player with no pool yet whose deck was built outside the event (webatrice#290) has that deck, main deck and
 * sideboard, submitted as their pool when it passes the checks above against itself: it is locked for later rounds
 * like any submitted pool, and only the host can clear it.
 * A refusal answers Response_DeckValidation with one line per problem, naming the cards.
 */
class Server_PrereleaseDeckValidation : public Server_DeckValidationStrategy
{
public:
    static constexpr int kMinMainDeck = 40;
    static constexpr int kCommanderDeckSize = 100;

    /** Limits a pool-built deck is checked against. A Commander draft uses 60 cards and allows duplicates. */
    struct DeckRules
    {
        bool commander = false;
        bool singleton = true;
        int deckSize = kCommanderDeckSize;
    };

    explicit Server_PrereleaseDeckValidation(int eventId, bool commander = false)
        : eventId(eventId), commander(commander)
    {
    }

    Response::ResponseCode
    validate(Server_Game *game, Server_Player *player, DeckList *deck, ResponseContainer &rc) override;

    /** The problems with @p deck for @p pool, empty when it is legal. Pure, for tests. */
    static QStringList problems(const DeckList &deck, const QList<PrereleasePoolCard> &pool, bool commander = false);
    /** The problems with @p deck for @p pool under @p rules: Commander size and singleton can be relaxed. */
    static QStringList problems(const DeckList &deck, const QList<PrereleasePoolCard> &pool, const DeckRules &rules);
    /** @p deck's main deck and sideboard as a pool, one entry per printing with its copies. Pure, for tests. */
    static QList<PrereleasePoolCard> poolFromDeck(const DeckList &deck);
    static bool isBasicLand(const QString &name);

private:
    int eventId;
    bool commander;
};

#endif
