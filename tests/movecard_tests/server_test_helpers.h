#pragma once

#include "keep_hands_test_helper.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"

class FakeServer : public Server
{
public:
    FakeServer()
    {
        setDatabaseInterface(new Servatrice_InMemoryDatabaseInterface());
    }
};

/// The position of the option keyed @p key in @p game's open prompt, or -1. The server may order a list (creature
/// types: the player's own first), so tests answer by key rather than by a fixed position.
template <typename Game> inline int pendingOptionIndex(const Game *game, const QString &key)
{
    const auto *pending = game ? game->getPendingResolve() : nullptr;
    if (!pending) {
        return -1;
    }
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].key == key) {
            return i;
        }
    }
    return -1;
}
