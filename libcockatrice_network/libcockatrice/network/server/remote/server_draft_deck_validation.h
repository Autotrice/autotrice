/** @file server_draft_deck_validation.h
 *  @brief Checks a Draft Commander deck against the drafted pool.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_DECK_VALIDATION_H
#define SERVER_DRAFT_DECK_VALIDATION_H

#include "game/server_deck_validation_strategy.h"

/**
 * A deck may be used in a Draft Commander lobby only when it is built from the player's drafted pool (the same
 * Server_PrereleasePools entry a prerelease event uses) and has at least 60 main-deck cards. Unlike the prerelease
 * check it never adopts the deck itself as the pool: the draft is the only source of cards, so a late joiner
 * cannot bring their own deck.
 */
class Server_DraftDeckValidation : public Server_DeckValidationStrategy
{
public:
    static constexpr int kMinMainDeck = 60;

    explicit Server_DraftDeckValidation(int eventId) : eventId(eventId)
    {
    }

    Response::ResponseCode
    validate(Server_Game *game, Server_Player *player, DeckList *deck, ResponseContainer &rc) override;

private:
    int eventId;
};

#endif
