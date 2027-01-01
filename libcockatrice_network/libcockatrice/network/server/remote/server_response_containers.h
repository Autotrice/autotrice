#ifndef SERVER_RESPONSE_CONTAINERS_H
#define SERVER_RESPONSE_CONTAINERS_H

#include <QFlags>
#include <QList>
#include <QPair>
#include <algorithm>
#include <libcockatrice/protocol/pb/server_message.pb.h>

class Event_GameLogNotice;
class GameEvent;

namespace google
{
namespace protobuf
{
class Message;
}
} // namespace google
class Server_Game;

/// web#856: which spells a notice the recorder keys by spell is about. Never on the wire.
struct NoticeSpells
{
    /// The stack card being resolved: a refusal without a card id, or a partial resolve.
    int cardId = -1;
    /// Partial resolve: whose spell that is. -1: the notice's own player.
    int casterId = -1;
    /// Undo: the oldest resolve record it takes back, and the (caster, stack card) of each resolve it takes back.
    int undoneFromRecordId = -1;
    QList<QPair<int, int>> undone;
    /// Smallest resolve/snapshot entry id the command emitting this notice could push (game->nextUndoEntryId() when
    /// enqueued); lets NoticeState avoid blaming an older unrelated entry when no entry is pushed.
    int minRecordId = -1;
    /// Owner's library shuffle count when a hidden commander-zone-change notice was queued; lets NoticeState detect a
    /// shuffle that ran later in the same command before sendToGame() recorded the notice.
    int shuffleCount = -1;
};

class GameEventStorageItem
{
public:
    enum EventRecipient
    {
        SendToPrivate = 0x01,
        SendToOthers = 0x02
    };
    Q_DECLARE_FLAGS(EventRecipients, EventRecipient)
private:
    GameEvent *event;
    EventRecipients recipients;
    int privatePlayerId;
    bool aside;
    NoticeSpells spells;

public:
    GameEventStorageItem(const ::google::protobuf::Message &_event,
                         int _playerId,
                         EventRecipients _recipients,
                         int _privatePlayerId = -1,
                         bool _aside = false);
    ~GameEventStorageItem();

    [[nodiscard]] const GameEvent &getGameEvent() const
    {
        return *event;
    }
    [[nodiscard]] EventRecipients getRecipients() const
    {
        return recipients;
    }
    /// The player who gets the private copy, or -1 when the event names none and follows the events around it.
    [[nodiscard]] int getPrivatePlayerId() const
    {
        return privatePlayerId;
    }
    /// Sent by itself after the other events (GameEventStorage::enqueuePrivateAside).
    [[nodiscard]] bool isAside() const
    {
        return aside;
    }
    [[nodiscard]] const NoticeSpells &getSpells() const
    {
        return spells;
    }
    void setSpells(const NoticeSpells &_spells)
    {
        spells = _spells;
    }
};
Q_DECLARE_OPERATORS_FOR_FLAGS(GameEventStorageItem::EventRecipients)

class GameEventStorage
{
private:
    ::google::protobuf::Message *gameEventContext;
    QList<GameEventStorageItem *> gameEventList;
    int privatePlayerId;
    int forcedByJudge = -1;
    int resolveControllerId = -1; ///< see ResolvedByScope
    int resolvedById = -1;
    int resolvingCardId = -1; ///< see setResolvingCard
    int undoneFromRecordId = -1; ///< see setUndone
    QList<QPair<int, int>> undone;
    bool overwriteOwnership = false;

public:
    GameEventStorage();
    ~GameEventStorage();

    void setGameEventContext(const ::google::protobuf::Message &_gameEventContext);
    [[nodiscard]] ::google::protobuf::Message *getGameEventContext() const
    {
        return gameEventContext;
    }
    [[nodiscard]] const QList<GameEventStorageItem *> &getGameEventList() const
    {
        return gameEventList;
    }
    [[nodiscard]] int getPrivatePlayerId() const
    {
        return privatePlayerId;
    }
    void setForcedByJudge(int playerId)
    {
        forcedByJudge = playerId;
    }
    [[nodiscard]] int getForcedByJudge() const
    {
        return forcedByJudge;
    }
    void setOverwriteOwnership(bool shouldOverwriteOwnership)
    {
        overwriteOwnership = shouldOverwriteOwnership;
    }

    void enqueueGameEvent(const ::google::protobuf::Message &event,
                          int playerId,
                          GameEventStorageItem::EventRecipients recipients = GameEventStorageItem::SendToPrivate |
                                                                             GameEventStorageItem::SendToOthers,
                          int _privatePlayerId = -1);
    /// Queues an event for @p recipientId alone that the others must not even notice: it is sent by itself after the
    /// other events, so it never changes how those are split into containers.
    void enqueuePrivateAside(const ::google::protobuf::Message &event, int playerId, int recipientId);
    /// Enqueues a log notice and records @p minRecordId (game->nextUndoEntryId() at enqueue time) on its NoticeSpells.
    void enqueueNoticeEvent(const Event_GameLogNotice &notice, int playerId, int minRecordId);
    /// Stamps @p shuffleCount (game->libraryShuffleCount(ownerId)) onto the notice just enqueued.
    void setLastNoticeShuffleCount(int shuffleCount);
    /// Sends the queued events in order. A container has one private recipient, so a new pair of containers starts
    /// whenever the recipient changes; otherwise the last one would get every player's hidden cards.
    void sendToGame(Server_Game *game);
    /// Sends the events queued so far and empties the queue, keeping the context, the private player and the judge
    /// flags for the events queued after it. For a game change that clients must see after what came before it.
    void flushToGame(Server_Game *game);
    /// Takes the events queued after the first @p count out again: what they tell was put back.
    void dropEventsAfter(int count);

    /// OPPONENT-RESOLVES: while it lives, the notices that say how a resolve of @p controllerId went also say that
    /// @p resolvedById pressed Resolve (Event_GameLogNotice.resolved_by_player_id). -1: the controller did, and the
    /// notices stay as they are.
    class ResolvedByScope
    {
    public:
        ResolvedByScope(GameEventStorage &_ges, int controllerId, int resolvedById)
            : ges(_ges), oldControllerId(_ges.resolveControllerId), oldResolvedById(_ges.resolvedById),
              oldResolvingCardId(_ges.resolvingCardId), oldUndoneFromRecordId(_ges.undoneFromRecordId),
              oldUndone(_ges.undone)
        {
            ges.resolveControllerId = controllerId;
            ges.resolvedById = resolvedById;
        }
        ~ResolvedByScope()
        {
            ges.resolveControllerId = oldControllerId;
            ges.resolvedById = oldResolvedById;
            ges.resolvingCardId = oldResolvingCardId;
            ges.undoneFromRecordId = oldUndoneFromRecordId;
            ges.undone = oldUndone;
        }
        ResolvedByScope(const ResolvedByScope &) = delete;
        ResolvedByScope &operator=(const ResolvedByScope &) = delete;

    private:
        GameEventStorage &ges;
        int oldControllerId;
        int oldResolvedById;
        int oldResolvingCardId;
        int oldUndoneFromRecordId;
        QList<QPair<int, int>> oldUndone;
    };
    /// web#856: the stack card being resolved, until the enclosing ResolvedByScope ends. Most resolve refusals are
    /// sent without a card id; the notice recorder needs to know which spell they are about. Nothing on the wire
    /// changes.
    void setResolvingCard(int cardId)
    {
        resolvingCardId = cardId;
    }
    /// web#856: what the undo notices that follow take back, until the enclosing ResolvedByScope ends.
    void setUndone(int fromRecordId, const QList<QPair<int, int>> &spells)
    {
        undoneFromRecordId = fromRecordId;
        undone = spells;
    }

private:
    /// Stamps the resolving card on the item just added, when @p notice needs it to be recorded.
    void noteResolvingCard(const Event_GameLogNotice *notice);
};

class ResponseContainer
{
private:
    int cmdId;
    ::google::protobuf::Message *responseExtension;
    QList<QPair<ServerMessage::MessageType, ::google::protobuf::Message *>> preResponseQueue, postResponseQueue;

public:
    ResponseContainer(int _cmdId);
    ~ResponseContainer();

    [[nodiscard]] int getCmdId() const
    {
        return cmdId;
    }
    void setResponseExtension(::google::protobuf::Message *_responseExtension)
    {
        responseExtension = _responseExtension;
    }
    [[nodiscard]] ::google::protobuf::Message *getResponseExtension() const
    {
        return responseExtension;
    }
    void enqueuePreResponseItem(ServerMessage::MessageType type, ::google::protobuf::Message *item)
    {
        preResponseQueue.append(qMakePair(type, item));
    }
    void enqueuePostResponseItem(ServerMessage::MessageType type, ::google::protobuf::Message *item)
    {
        postResponseQueue.append(qMakePair(type, item));
    }
    [[nodiscard]] const QList<QPair<ServerMessage::MessageType, ::google::protobuf::Message *>> &
    getPreResponseQueue() const
    {
        return preResponseQueue;
    }
    [[nodiscard]] const QList<QPair<ServerMessage::MessageType, ::google::protobuf::Message *>> &
    getPostResponseQueue() const
    {
        return postResponseQueue;
    }
};

#endif
