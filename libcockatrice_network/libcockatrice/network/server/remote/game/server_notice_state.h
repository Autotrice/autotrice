#ifndef SERVER_NOTICE_STATE_H
#define SERVER_NOTICE_STATE_H

#include "../server_response_containers.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <optional>

class Server_AbstractParticipant;
class Server_Game;

/// The lethal alert a loss notice of @p type stands for. Defined beside Server_Game::playerWouldLose, which keeps the
/// one file that names the loss notice types (LossPointTest).
std::optional<LethalAlert::Reason> lethalAlertOf(Event_GameLogNotice::NoticeType type);

/// web#856: the log notices a client that joins late still has to act on, kept as typed state for the game state
/// snapshot (reconnect, replay seeks). Fed from the events as they are sent. It is no part of GameStateSnapshot, so
/// undo doesn't roll it back; instead fill() drops what the board no longer supports.
class NoticeState
{
public:
    /// Notes one copy of @p notice as it is sent: @p playerId is the event's player, @p privatePlayerId who gets the
    /// private copy. @p spells: the resolve being refused or done in part, or the resolves undone.
    void record(const Server_Game &game,
                const Event_GameLogNotice &notice,
                int playerId,
                GameEventStorageItem::EventRecipients recipients,
                int privatePlayerId,
                const NoticeSpells &spells = {});
    /// A turn began: the partial-resolve reminder was for the turn before, and @p playerId's unanswered commander
    /// returns lapse.
    void turnStarted(int playerId);
    /// Monotonic count of shuffles of @p playerId's library in this game.
    int libraryShuffleCount(int playerId) const;
    /// @p playerId's library was shuffled: bump its shuffle count and hide positions on open library commander offers.
    void libraryShuffled(int playerId);
    /// @p playerId undid a draw: any open empty-library alert for them is cleared.
    void drawUndone(int playerId);
    /// A card left @p ownerId's stack: any open resolve refusal for it is dropped so a later recast never inherits it.
    void stackCardRemoved(int ownerId, int cardId);
    /// A player conceded or left.
    void clearPlayer(int playerId);
    void clearAll();
    /// Writes what is still true, redacted for @p recipient (null only when @p omniscient).
    void fill(Event_GameStateChanged &event,
              const Server_Game &game,
              const Server_AbstractParticipant *recipient,
              bool omniscient) const;

    /// A refusal about a move by hand (plot, foretell, companion): only a log line, nothing is left open.
    static bool isMoveNoticeReason(const QString &reason);

private:
    struct Refusal
    {
        int ownerId = -1; ///< whose stack holds the spell
        int actorId = -1; ///< who was refused; the redacted copy carries this player
        int cardId = -1;
        QString stackName; ///< the card's name when refused
        /// The copy the actor (and whoever sees their private events) got, and the one everybody else got (absent:
        /// nobody else was told).
        OpenResolveRefusal full;
        std::optional<OpenResolveRefusal> others;
        int audienceId = -1; ///< whose private events the full copy is; -1: everybody got the same
    };
    struct Partial
    {
        struct Text
        {
            QString cardName;
            QString warning;
        };
        int playerId = -1;
        int cardId = -1; ///< the spell on the stack
        int casterId = -1; ///< whose spell that is
        /// The newest resolve record when it was recorded: a rewind to that record or an older one drops it.
        int recordMark = -1;
        /// The copy the caster got, and the one everybody else got, as for Refusal.
        Text full;
        std::optional<Text> others;
        int audienceId = -1;
    };
    struct Offer
    {
        int cardId = -1;
        QString zoneName;
        QString cardName;   ///< as the notice said it
        QString cardAtZone; ///< the card's name when offered
        int chapters = 0;
        bool positionKnown = true; ///< cleared once the library is shuffled so reconnect never leaks the new index
    };
    struct EmptyLibrary
    {
        int playerId = -1;
        int recordMark = -1; ///< >= 0: the resolve/snapshot entry that raised it; -1: none yet
        int casterId = -1;
        int cardId = -1;
    };
    struct GameEnd
    {
        int playerId = -1;
        QString cardName;
        bool wins = false;
        int recordMark = -1;
        int casterId = -1;
        int cardId = -1;
    };

    void recordRefusal(const Server_Game &game,
                       const Event_GameLogNotice &notice,
                       int playerId,
                       GameEventStorageItem::EventRecipients recipients,
                       int privatePlayerId,
                       int refusedCardId);
    void recordPartial(const Event_GameLogNotice &notice,
                       int playerId,
                       GameEventStorageItem::EventRecipients recipients,
                       int privatePlayerId,
                       const NoticeSpells &spells,
                       int recordMark);

    QList<Refusal> refusedSpells;
    std::optional<Partial> partial;
    QMap<int, QList<Offer>> commanderReturns; ///< by owner
    QMap<int, int> shuffleCounts;             ///< by library owner; monotonic within a game
    QMap<int, QList<Offer>> sagaSacrifices;   ///< by controller
    QList<EmptyLibrary> emptyLibrary;
    QSet<QPair<int, int>> lethal; ///< player id and LethalAlert::Reason
    QList<GameEnd> gameEnds;
};

#endif
