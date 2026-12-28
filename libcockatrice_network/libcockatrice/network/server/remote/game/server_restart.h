#ifndef SERVER_RESTART_H
#define SERVER_RESTART_H

#include <QList>
#include <libcockatrice/utility/card_ref.h>

/// One card a restart leaves in the game. It names the card's identity, never a pointer: the old Server_Card objects
/// are deleted when the zones are rebuilt.
struct RestartKeep
{
    int ownerId = -1; ///< who owns the card; the rebuilt library of this player loses one matching copy
    CardRef card;     ///< name and printing of the card
};

/// A request to restart the game (CR 727): the activator goes first, and every kept card enters the activator's
/// battlefield as a new object when the new game starts.
struct RestartRequest
{
    int activatorId = -1;
    QList<RestartKeep> keep;
};

#endif
