#include "server_response_containers.h"

#include "game/server_game.h"
#include "libcockatrice/protocol/pb/event_game_log_notice.pb.h"
#include "libcockatrice/protocol/pb/game_event.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/game_event_context.pb.h"

#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <libcockatrice/rules/cost_words.h>
#include <utility>

GameEventStorageItem::GameEventStorageItem(const ::google::protobuf::Message &_event,
                                           int _playerId,
                                           EventRecipients _recipients,
                                           int _privatePlayerId,
                                           bool _aside)
    : event(new GameEvent), recipients(_recipients), privatePlayerId(_privatePlayerId), aside(_aside)
{
    event->GetReflection()->MutableMessage(event, _event.GetDescriptor()->FindExtensionByName("ext"))->CopyFrom(_event);
    event->set_player_id(_playerId);
}

GameEventStorageItem::~GameEventStorageItem()
{
    delete event;
}

namespace
{
/// The notice with the cost tokens of its reason in words, so no client reads a script token.
Event_GameLogNotice wordedNotice(const Event_GameLogNotice &notice)
{
    Event_GameLogNotice worded = notice;
    if (worded.has_reason()) {
        worded.set_reason(
            rules::proseCostInWords(QString::fromStdString(notice.reason()), QString::fromStdString(notice.card_name()))
                .toStdString());
    }
    return worded;
}
} // namespace

GameEventStorage::GameEventStorage() : gameEventContext(nullptr), privatePlayerId(0)
{
}

GameEventStorage::~GameEventStorage()
{
    delete gameEventContext;
    for (int i = 0; i < gameEventList.size(); ++i) {
        delete gameEventList[i];
    }
}

void GameEventStorage::setGameEventContext(const ::google::protobuf::Message &_gameEventContext)
{
    delete gameEventContext;
    gameEventContext = new GameEventContext;
    gameEventContext->GetReflection()
        ->MutableMessage(gameEventContext, _gameEventContext.GetDescriptor()->FindExtensionByName("ext"))
        ->CopyFrom(_gameEventContext);
}

void GameEventStorage::enqueueGameEvent(const ::google::protobuf::Message &event,
                                        int playerId,
                                        GameEventStorageItem::EventRecipients recipients,
                                        int _privatePlayerId)
{
    const auto *notice = dynamic_cast<const Event_GameLogNotice *>(&event);
    if (notice) {
        Event_GameLogNotice named = wordedNotice(*notice);
        if (resolvedById != -1 && playerId == resolveControllerId &&
            (named.notice_type() == Event_GameLogNotice::CARD_RESOLVED ||
             named.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED ||
             named.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
             named.notice_type() == Event_GameLogNotice::OFFER_GROUP_STOPPED)) {
            named.set_resolved_by_player_id(resolvedById);
        }
        // web#856: a refused move by hand leaves nothing open, so clients need not read the reason to know that.
        if (notice->notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
            NoticeState::isMoveNoticeReason(QString::fromStdString(notice->reason()))) {
            named.set_move_notice(true);
        }
        gameEventList.append(new GameEventStorageItem(named, playerId, recipients, _privatePlayerId));
    } else {
        gameEventList.append(new GameEventStorageItem(event, playerId, recipients, _privatePlayerId));
    }
    noteResolvingCard(notice);
    if (_privatePlayerId != -1) {
        privatePlayerId = _privatePlayerId;
    }
}

void GameEventStorage::enqueuePrivateAside(const ::google::protobuf::Message &event, int playerId, int recipientId)
{
    const auto *notice = dynamic_cast<const Event_GameLogNotice *>(&event);
    const Event_GameLogNotice worded = notice ? wordedNotice(*notice) : Event_GameLogNotice();
    gameEventList.append(new GameEventStorageItem(notice ? worded : event, playerId,
                                                  GameEventStorageItem::SendToPrivate, recipientId, true));
    noteResolvingCard(notice);
}

void GameEventStorage::enqueueNoticeEvent(const Event_GameLogNotice &notice, int playerId, int minRecordId)
{
    enqueueGameEvent(notice, playerId);
    NoticeSpells spells = gameEventList.last()->getSpells();
    spells.cardId = resolvingCardId;
    spells.casterId = resolveControllerId;
    spells.minRecordId = minRecordId;
    gameEventList.last()->setSpells(spells);
}

void GameEventStorage::setLastNoticeShuffleCount(int shuffleCount)
{
    if (gameEventList.isEmpty()) {
        return;
    }
    NoticeSpells spells = gameEventList.last()->getSpells();
    spells.shuffleCount = shuffleCount;
    gameEventList.last()->setSpells(spells);
}

void GameEventStorage::noteResolvingCard(const Event_GameLogNotice *notice)
{
    if (!notice) {
        return;
    }
    const auto type = notice->notice_type();
    NoticeSpells spells;
    if (type == Event_GameLogNotice::RESOLVE_REFUSED && !notice->has_card_id()) {
        spells.cardId = resolvingCardId;
    } else if (type == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
        spells.cardId = resolvingCardId;
        spells.casterId = resolveControllerId;
    } else if (type == Event_GameLogNotice::RESOLVE_UNDONE || type == Event_GameLogNotice::COMBAT_DAMAGE_UNDONE) {
        spells.undoneFromRecordId = undoneFromRecordId;
        spells.undone = undone;
    }
    gameEventList.last()->setSpells(spells);
}

void GameEventStorage::sendToGame(Server_Game *game)
{
    if (gameEventList.isEmpty()) {
        return;
    }

    // A judge acting for a player takes every private event of the command.
    const bool judgeOwnsAll = forcedByJudge != -1 && overwriteOwnership;
    if (judgeOwnsAll) {
        setOverwriteOwnership(false);
    }

    GameEventContainer *contPrivate = nullptr;
    GameEventContainer *contOthers = nullptr;
    int recipient = -1;

    const auto startBatch = [&] {
        contPrivate = new GameEventContainer;
        contOthers = new GameEventContainer;
        recipient = -1;
        if (forcedByJudge != -1) {
            contPrivate->set_forced_by_judge(forcedByJudge);
            contOthers->set_forced_by_judge(forcedByJudge);
        }
        if (gameEventContext) {
            contPrivate->mutable_context()->CopyFrom(*gameEventContext);
            contOthers->mutable_context()->CopyFrom(*gameEventContext);
        }
    };
    const auto sendBatch = [&] {
        const int id = judgeOwnsAll ? forcedByJudge : recipient != -1 ? recipient : privatePlayerId;
        if (contPrivate->event_list_size() == 0 && contOthers->event_list_size() == 0) {
            delete contPrivate;
            delete contOthers;
            return;
        }
        game->sendGameEventContainer(contPrivate, GameEventStorageItem::SendToPrivate, id);
        if (contOthers->event_list_size() == 0) {
            delete contOthers; // an empty message would tell them that something private happened
            return;
        }
        game->sendGameEventContainer(contOthers, GameEventStorageItem::SendToOthers, id);
    };

    // web#856: the game keeps what a late joiner still has to act on, with each copy's audience.
    for (const auto &i : gameEventList) {
        const GameEvent &event = i->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const int named = i->getPrivatePlayerId();
            const int id = judgeOwnsAll ? forcedByJudge : named != -1 ? named : privatePlayerId;
            game->recordNotice(event.GetExtension(Event_GameLogNotice::ext), event.player_id(), i->getRecipients(), id,
                               i->getSpells());
        }
    }

    startBatch();
    for (const auto &i : gameEventList) {
        if (i->isAside()) {
            continue;
        }
        const int itemRecipient = i->getPrivatePlayerId();
        if (itemRecipient != -1 && !judgeOwnsAll) {
            if (recipient != -1 && recipient != itemRecipient) {
                sendBatch();
                startBatch();
            }
            recipient = itemRecipient;
        }
        const GameEvent &event = i->getGameEvent();
        const GameEventStorageItem::EventRecipients recipients = i->getRecipients();
        if (recipients.testFlag(GameEventStorageItem::SendToPrivate)) {
            contPrivate->add_event_list()->CopyFrom(event);
        }
        if (recipients.testFlag(GameEventStorageItem::SendToOthers)) {
            contOthers->add_event_list()->CopyFrom(event);
        }
    }
    sendBatch();
    for (const auto &i : gameEventList) {
        if (i->isAside()) {
            auto *cont = new GameEventContainer;
            if (forcedByJudge != -1) {
                cont->set_forced_by_judge(forcedByJudge);
            }
            cont->add_event_list()->CopyFrom(i->getGameEvent());
            game->sendGameEventContainer(cont, GameEventStorageItem::SendToPrivate, i->getPrivatePlayerId());
        }
    }
}

void GameEventStorage::flushToGame(Server_Game *game)
{
    if (gameEventList.isEmpty()) {
        return;
    }
    const bool keepOwnership = overwriteOwnership; // sendToGame spends it; the rest of the command still needs it
    sendToGame(game);
    overwriteOwnership = keepOwnership;
    qDeleteAll(gameEventList);
    gameEventList.clear();
}

void GameEventStorage::dropEventsAfter(int count)
{
    while (gameEventList.size() > count) {
        delete gameEventList.takeLast();
    }
}

ResponseContainer::ResponseContainer(int _cmdId) : cmdId(_cmdId), responseExtension(nullptr)
{
}

ResponseContainer::~ResponseContainer()
{
    delete responseExtension;
    for (int i = 0; i < preResponseQueue.size(); ++i) {
        delete preResponseQueue[i].second;
    }
    for (int i = 0; i < postResponseQueue.size(); ++i) {
        delete postResponseQueue[i].second;
    }
}
