#ifndef SERVER_STACK_SERVICE_H
#define SERVER_STACK_SERVICE_H

#include <QList>
#include <QString>
#include <QtGlobal>

class Server_Game;
class Server_Card;

/// A card on some player's stack zone. Card ids are per player, so the pair is the identity; `batch` is not part of it.
struct StackRef
{
    int playerId = -1;
    int cardId = -1;
    quint64 batch = 0; ///< the command that put it on the stack: what one command put there is simultaneous (CR 603.3b)
    bool operator==(const StackRef &other) const
    {
        return playerId == other.playerId && cardId == other.cardId;
    }
};

/// #4657 slice 3: the stack's global order (the data stays in Server_Game::RulesState).
class StackService
{
public:
    explicit StackService(Server_Game &_game) : game(_game)
    {
    }
    void stackCardAdded(int playerId, int cardId);
    void stackCardRemoved(int playerId, int cardId);
    /// Drops every entry of one player (their stack zone was emptied or destroyed).
    void stackPurgePlayer(int playerId);
    /// An undo's restore: moves the entry to index (clamped) with the batch it left with; no effect if the card is
    /// not on a stack or index < 0.
    void setStackSlot(int playerId, int cardId, int index);
    /// Renames an entry in place when an undo gives a card back its old id after it returned to the stack.
    void renameStackCard(int playerId, int oldCardId, int newCardId);
    /// Slot of a card in the global order, bottom to top, or -1.
    int globalStackIndexOf(int playerId, int cardId) const;
    const QList<StackRef> &getStackOrder() const;
    /// OPPONENT-RESOLVES: per entry of the stack order, the opponent who may resolve it too (-1: none), see
    /// serverrules::opponentWhoMayResolve.
    [[nodiscard]] QList<int> stackResolvers() const;

private:
    Server_Game &game;
};

#endif
