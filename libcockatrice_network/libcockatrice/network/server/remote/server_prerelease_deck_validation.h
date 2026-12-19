/** @file server_prerelease_deck_validation.h
 *  @brief Checks a prerelease deck against the player's event pool (cockatrice-commander#722).
 *  @ingroup Server
 */
#ifndef SERVER_PRERELEASE_DECK_VALIDATION_H
#define SERVER_PRERELEASE_DECK_VALIDATION_H

#include "game/game_config.h"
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
 * In a Commander event the same checks apply with the DeckRules limits instead: the deck size (exactly 100, or at
 * least 60 for Commander Limited), 1 to maxCommanders cards flagged (isCommander), one copy of every non-basic when
 * singleton is on, and the commander itself from the pool. The commander's legendary-creature restriction, the
 * Limited Partner pairing and colour identity are the client's checks: the server has no card data to compute them
 * from, so it only refuses a basic land as commander.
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

    /** Limits a pool-built deck is checked against: the Commander limited rule set. */
    struct DeckRules
    {
        bool commander = false;
        bool singleton = true;
        int deckSize = kCommanderDeckSize;
        /** deckSize is a minimum, not an exact count (Commander Limited is 60+). */
        bool atLeast = false;
        /** Commanders allowed: 1, or 2 with the Limited Partner Variant (the pairing itself is client-side). */
        int maxCommanders = 1;
    };

    explicit Server_PrereleaseDeckValidation(int eventId, bool commander = false)
        : Server_PrereleaseDeckValidation(eventId, DeckRules{.commander = commander})
    {
    }
    Server_PrereleaseDeckValidation(int eventId, const DeckRules &rules) : eventId(eventId), rules(rules)
    {
    }

    /** The rules of a Commander limited preset (ignoreColorIdentity is not a server check). */
    static DeckRules fromConfig(bool commander, const CommanderLimitedConfig &config);

    /** The rules this event's decks are checked against. */
    const DeckRules &getRules() const
    {
        return rules;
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
    DeckRules rules;
};

#endif
