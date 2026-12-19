/** @file server_draft_deck_validation.h
 *  @brief Checks a draft deck (regular or Commander) against the drafted pool.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_DECK_VALIDATION_H
#define SERVER_DRAFT_DECK_VALIDATION_H

#include "game/server_deck_validation_strategy.h"

/**
 * A deck may be used in a draft lobby only when it is built from the player's drafted pool (the same
 * Server_PrereleasePools entry a prerelease event uses). A regular draft deck has at least 40 main-deck cards;
 * a Draft Commander deck has at least 60 and one card marked as its commander. Unlike the prerelease check it
 * never adopts the deck itself as the pool: the draft is the only source of cards, so a late joiner cannot
 * bring their own deck.
 */
class Server_DraftDeckValidation : public Server_DeckValidationStrategy
{
public:
    static constexpr int kMinMainDeck = 40;
    static constexpr int kMinCommanderMainDeck = 60;

    explicit Server_DraftDeckValidation(int eventId, bool commander = true) : eventId(eventId), commander(commander)
    {
    }

    /** The main-deck minimum this validation enforces: 60 for a Commander draft, 40 for a regular one. */
    int minMainDeck() const
    {
        return commander ? kMinCommanderMainDeck : kMinMainDeck;
    }

    Response::ResponseCode
    validate(Server_Game *game, Server_Player *player, DeckList *deck, ResponseContainer &rc) override;

private:
    int eventId;
    bool commander;
};

#endif
