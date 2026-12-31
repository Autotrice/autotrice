#include "movecard_test_fixture.h"

#include "game/game_config.h"
#include "game/server_player.h"
#include "keep_hands_test_helper.h"

#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>

namespace movecard_test
{

unsigned int LowestRng::rand(int min, int)
{
    return static_cast<unsigned int>(min);
}

unsigned int QuietRng::rand(int min, int)
{
    return static_cast<unsigned int>(min);
}

unsigned int CountingRng::rand(int min, int)
{
    ++calls;
    return static_cast<unsigned int>(min);
}

unsigned int QueuedRng::rand(int min, int)
{
    if (queue.empty()) {
        return static_cast<unsigned int>(min);
    }
    const int next = queue.front();
    queue.pop_front();
    return static_cast<unsigned int>(next);
}

unsigned int ListQueuedRng::rand(int min, int)
{
    return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
}

QuietUserInterface::QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo)
    : Server_AbstractUserInterface(_server)
{
    setUserInfo(_userInfo);
}

int QuietUserInterface::getLastCommandTime() const
{
    return 0;
}

bool QuietUserInterface::addSaidMessageSize(int)
{
    return true;
}

void QuietUserInterface::sendProtocolItem(const Response &)
{
}

void QuietUserInterface::sendProtocolItem(const SessionEvent &)
{
}

void QuietUserInterface::sendProtocolItem(const GameEventContainer &)
{
}

void QuietUserInterface::sendProtocolItem(const RoomEvent &)
{
}

void NoticeRecordingUserInterface::sendProtocolItem(const GameEventContainer &container)
{
    for (const GameEvent &event : container.event_list()) {
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
        }
    }
}

void RefusalRecordingUserInterface::sendProtocolItem(const GameEventContainer &container)
{
    for (const GameEvent &event : container.event_list()) {
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            notices.append(notice.notice_type());
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                refusals.append(QString::fromStdString(notice.reason()));
            }
        }
    }
}

void RevealRecordingUserInterface::sendProtocolItem(const GameEventContainer &container)
{
    for (const GameEvent &event : container.event_list()) {
        if (event.HasExtension(Event_RevealCards::ext)) {
            const auto &reveal = event.GetExtension(Event_RevealCards::ext);
            reveals.append({event.player_id(), reveal.cards_size()});
        }
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
        }
    }
}

void SeenEventsUserInterface::sendProtocolItem(const GameEventContainer &container)
{
    for (const GameEvent &event : container.event_list()) {
        seen.append(event);
    }
}

void SentEventsUserInterface::sendProtocolItem(const GameEventContainer &container)
{
    for (const GameEvent &event : container.event_list()) {
        sent.append(event);
    }
}

const rules::CardScriptLibrary *ScriptedServer::getCardScriptLibrary() const
{
    return hasLibrary ? &library : nullptr;
}

void startSeatedGame(Server_Game *&game,
                     Server_Room *room,
                     const ServerInfo_User &creator,
                     const QList<Server_AbstractUserInterface *> &uis,
                     Server_Player **players,
                     const SeatedGameOptions &options,
                     ResponseContainer &rc)
{
    const int seats = uis.size();
    GameConfig config{.creatorInfo = creator,
                      .gameId = 1,
                      .description = QString(),
                      .password = QString(),
                      .maxPlayers = seats,
                      .gameTypes = QList<int>(),
                      .onlyBuddies = false,
                      .onlyRegistered = false,
                      .spectatorsAllowed = false,
                      .spectatorsNeedPassword = false,
                      .spectatorsCanTalk = false,
                      .spectatorsSeeEverything = false,
                      .startingLifeTotal = options.life,
                      .shareDecklistsOnLoad = false,
                      .shufflePlayers = false,
                      .commanderRules = options.commander,
                      .automateCardEffects = options.automate};
    game = new Server_Game(config, room);
    for (auto *ui : uis) {
        game->addPlayer(ui, rc, GameRoleInfo{}, false);
    }
    const auto all = game->getPlayers();
    for (int i = 0; i < seats; ++i) {
        players[i] = qobject_cast<Server_Player *>(all.value(i));
        ASSERT_NE(players[i], nullptr);
        Command_DeckSelect cmd;
        cmd.set_deck(options.deck);
        GameEventStorage ges;
        ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
        players[i]->setReadyStart(true);
    }
    QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    ASSERT_TRUE(game->getGameStarted());
    keepAllOpeningHands(game);
}

} // namespace movecard_test
