/** @file server_draft_deck_validation.h
 *  @brief Checks a Draft Commander deck against the drafted pool.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_DECK_VALIDATION_H
#define SERVER_DRAFT_DECK_VALIDATION_H

#include "game/server_deck_validation_strategy.h"

/**
 * A deck may be used in a Draft Commander lobby only when it is built from the player's drafted pool (the same
 * Server_PrereleasePools entry a prerelease event uses). In Commander mode (the default) it also needs a
 * designated commander and at least 60 main-deck cards; a regular draft only needs the pool-legal 40-card deck.
 * Unlike the prerelease check it never adopts the deck itself as the pool: the draft is the only source of
 * cards, so a late joiner cannot bring their own deck.
 */
class Server_DraftDeckValidation : public Server_DeckValidationStrategy
{
public:
    static constexpr int kMinMainDeck = 60;

    explicit Server_DraftDeckValidation(int eventId, bool commander = true) : eventId(eventId), commander(commander)
    {
    }

    Response::ResponseCode
    validate(Server_Game *game, Server_Player *player, DeckList *deck, ResponseContainer &rc) override;

private:
    int eventId;
    bool commander;
};

#endif
