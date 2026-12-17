#ifndef SERVER_JOURNAL_H
#define SERVER_JOURNAL_H

#include <QList>
#include <QPair>
#include <QString>
#include <functional>
#include <libcockatrice/protocol/pb/game_commands.pb.h>

class Server_Game;

/// L1: a card a journaled command names, as it was before the command ran. A replay is only allowed while every
/// reference still points at the same object (same id in the same zone, same name, same zone-change count).
struct JournalRef
{
    int playerId = -1;
    QString zone;
    int cardId = -1;
    QString name;
    int zoneChanges = 0;
};

/// L1: one command a player sent that the server accepted. Server-side only: never sent to any client.
struct JournalEntry
{
    int senderId = -1;
    GameCommand command;
    QList<JournalRef> refs;
    int newOffers = 0;        ///< offered tokens the command put on any stack
    bool opensPrompt = false; ///< the command left a question waiting
    QString cardName;         ///< the card the command names, for notices (empty when none)
};

/// L1: the rolling list of gated commands of the current turn, owned by Server_Game, plus the state of a shortcut
/// run. Gated commands: casting and activating (moves to the stack, Command_ActivateAbility), Command_PayCost,
/// Command_ResolveCard and Command_PromptResponse.
class ServerJournal
{
public:
    /// What processGameCommand captures before dispatching a gated command, finished by record() on success.
    struct Pending
    {
        bool gated = false;
        QList<JournalRef> refs;
        QList<QPair<int, int>> offersBefore;
        QString cardName;
    };

    static constexpr int MaxEntries = 200;

    /// True for the commands that are journaled.
    static bool isGated(const GameCommand &command);
    /// Captures the references of @p command (a gated command of player @p senderId) before it runs.
    static Pending begin(const Server_Game *game, int senderId, const GameCommand &command);
    /// Appends the command that just returned RespOk. Clears the list first when the turn changed. Does nothing
    /// while a shortcut runs (its repeats are not journaled).
    void record(const Server_Game *game, int senderId, const GameCommand &command, const Pending &pending);
    /// Drops the entries of an earlier turn, so a read before the first gated command of a turn sees none.
    void expire(const Server_Game *game);
    void clear();

    int size() const
    {
        return entries.size();
    }
    const JournalEntry *at(int index) const
    {
        return index >= 0 && index < entries.size() ? &entries[index] : nullptr;
    }
    const JournalEntry *last() const
    {
        return entries.isEmpty() ? nullptr : &entries.last();
    }

    /// The offered tokens (player id, card id) on every stack.
    static QList<QPair<int, int>> offerKeys(const Server_Game *game);

    bool running = false;
    bool stopRequested = false;
    /// Test seam: called after every iteration of a run, with the number of iterations done.
    std::function<void(int)> afterIterationForTest;

private:
    QList<JournalEntry> entries;
    int turn = -1;
};

#endif
