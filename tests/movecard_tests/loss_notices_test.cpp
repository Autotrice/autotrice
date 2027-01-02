/** @file loss_notices_test.cpp
 *  @brief A draw that asks for more cards than the library holds is announced once (CR 704.5b, 121.4);
 *         life and poison loss notices stay single for SetLife, ExchangeLife and Poison. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The first-player d20 roll-off gives seat 0 the highest roll; everything else is the lowest value.
class LowestRng : public RNG_Abstract
{
public:
    QList<int> d20 = {20, 1, 1};
    unsigned int rand(int min, int max) override
    {
        if (min == 1 && max == 20 && !d20.isEmpty()) {
            return static_cast<unsigned int>(d20.takeFirst());
        }
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    QList<Event_GameLogNotice> all;
    int count(Event_GameLogNotice::NoticeType type) const
    {
        int n = 0;
        for (const Event_GameLogNotice &notice : all) {
            n += notice.notice_type() == type ? 1 : 0;
        }
        return n;
    }
    QList<Event_GameLogNotice> ofType(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> result;
        for (const Event_GameLogNotice &notice : all) {
            if (notice.notice_type() == type) {
                result.append(notice);
            }
        }
        return result;
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"maniac", "Name:Test Maniac\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
               "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"swap", "Name:Test Swap\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ExchangeLife | ValidTgts$ Opponent\n"},
    {"drain", "Name:Test Drain\nManaCost:2\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 0\n"},
    {"poison", "Name:Test Poison\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Poison | Defined$ You | Num$ 10\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Maniac", "Test Swap", "Test Drain", "Test Poison"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LossNoticesTest : public ::testing::Test
{
protected:
    static constexpr int kEndStep = 10;
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    int playerCount = 2;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
        ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());
        for (auto *ui : uis) {
            ui->all.clear();
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }
    /// Moves the first card called @p name from the library or hand of @p player to @p destination.
    static Server_Card *put(Server_Player *player, const QString &name, const char *destination)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(from == ZoneNames::DECK ? index : cards[index]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, destination), 0, 0),
                          Response::RespOk);
                return zone(player, destination)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Draws until only @p left cards remain in the library of @p player.
    static void leaveInLibrary(Server_Player *player, int left)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->drawCards(ges, size(player, ZoneNames::DECK) - left), Response::RespOk);
    }

    int emptyNotices(int ui = 0) const
    {
        return uis[ui]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer container(0);
        GameEventStorage ges;
        const auto code = player->cmdResolveCard(cmd, container, ges);
        ges.sendToGame(game);
        return code;
    }

    void aim(Server_Player *caster, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer container(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, container, ges), Response::RespOk);
    }

    /// Runs @p draw against a fresh storage and delivers its events to the game.
    template <typename F> void run(F draw)
    {
        GameEventStorage ges;
        draw(ges);
        ges.sendToGame(game);
    }
};

} // namespace

TEST_F(LossNoticesTest, DrawingMoreThanTheLibraryHoldsAnnouncesOnce)
{
    startGame();
    leaveInLibrary(players[0], 2);
    uis[0]->all.clear();
    const int hand = size(players[0], ZoneNames::HAND);
    run([&](GameEventStorage &ges) { players[0]->drawCards(ges, 5); });
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(emptyNotices(0), 1);
    EXPECT_EQ(emptyNotices(1), 1); // every player sees it
    const auto list = uis[0]->ofType(Event_GameLogNotice::EMPTY_LIBRARY_DRAW);
    ASSERT_EQ(list.size(), 1);
}

TEST_F(LossNoticesTest, DrawingExactlyTheLibraryIsQuiet)
{
    startGame();
    leaveInLibrary(players[0], 2);
    uis[0]->all.clear();
    run([&](GameEventStorage &ges) { players[0]->drawCards(ges, 2); });
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 0);
    EXPECT_EQ(emptyNotices(), 0);
}

TEST_F(LossNoticesTest, DrawingFromAnEmptyLibraryAnnounces)
{
    startGame();
    leaveInLibrary(players[1], 0);
    uis[0]->all.clear();
    run([&](GameEventStorage &ges) { players[1]->drawCards(ges, 1); });
    EXPECT_EQ(emptyNotices(), 1);
}

TEST_F(LossNoticesTest, DrawingZeroOrLessIsQuiet)
{
    startGame();
    leaveInLibrary(players[0], 0);
    uis[0]->all.clear();
    run([&](GameEventStorage &ges) {
        players[0]->drawCards(ges, 0);
        players[0]->drawCards(ges, -2);
    });
    EXPECT_EQ(emptyNotices(), 0);
}

TEST_F(LossNoticesTest, TheDrawCommandAnnouncesAndUndoDrawDoesNotRepeat)
{
    startGame();
    leaveInLibrary(players[0], 1);
    uis[0]->all.clear();
    Command_DrawCards cmd;
    cmd.set_number(3);
    ResponseContainer container(0);
    run([&](GameEventStorage &ges) { ASSERT_EQ(players[0]->cmdDrawCards(cmd, container, ges), Response::RespOk); });
    EXPECT_EQ(emptyNotices(), 1);
    Command_UndoDraw undo;
    run([&](GameEventStorage &ges) { players[0]->cmdUndoDraw(undo, container, ges); });
    EXPECT_EQ(emptyNotices(), 1);
    // Once nothing is left to undo, a request says so.
    bool saidSo = false;
    for (int i = 0; i < 200 && !saidSo; ++i) {
        run([&](GameEventStorage &ges) {
            players[0]->cmdUndoDraw(undo, container, ges);
            saidSo = announced(ges, Event_GameLogNotice::UNDO_DRAW_FAILED);
        });
    }
    EXPECT_TRUE(saidSo);
}

TEST_F(LossNoticesTest, AMulliganIsQuiet)
{
    startGame();
    Command_Mulligan cmd;
    cmd.set_number(100); // more than the whole deck
    ResponseContainer container(0);
    run([&](GameEventStorage &ges) { players[0]->cmdMulligan(cmd, container, ges); });
    EXPECT_EQ(emptyNotices(), 0);
}

TEST_F(LossNoticesTest, AReplacementThatMayApplyLeavesTheNoticeOut)
{
    startGame();
    put(players[0], "Test Maniac", ZoneNames::TABLE);
    leaveInLibrary(players[0], 0);
    uis[0]->all.clear();
    run([&](GameEventStorage &ges) { players[0]->drawCards(ges, 1); });
    EXPECT_EQ(emptyNotices(), 0);
}

TEST_F(LossNoticesTest, TheMonarchEndStepSaysItOnce)
{
    startGame();
    leaveInLibrary(players[0], 0);
    uis[0]->all.clear();
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(emptyNotices(), 1);
}

TEST_F(LossNoticesTest, SetLifeToZeroAnnouncesOnce)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Drain", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 1);
}

TEST_F(LossNoticesTest, ExchangeLifeIntoZeroAnnouncesOnce)
{
    startGame();
    {
        GameEventStorage ges;
        players[1]->changeLife(-players[1]->getLifeTotal(), ges);
    }
    uis[0]->all.clear();
    Server_Card *spell = put(players[0], "Test Swap", ZoneNames::STACK);
    aim(players[0], spell, players[1]);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 1);
}

TEST_F(LossNoticesTest, TenPoisonAnnouncesOnce)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Poison", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 1);
}

// The 10-poison loss (CR 704.5c) holds in every format, not only under Commander rules.
TEST_F(LossNoticesTest, TenPoisonAnnouncesOnceOutsideCommander)
{
    startGame(false);
    ASSERT_NE(players[0]->getPoisonCounterId(), -1);
    Server_Card *spell = put(players[0], "Test Poison", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(players[0]->getPoisonCounterId())->getCount(), 10);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 1);
}

TEST_F(LossNoticesTest, HandSetPoisonAnnouncesOutsideCommanderButNotBelowTen)
{
    startGame(false);
    const int poisonId = players[0]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    const auto setPoison = [&](int value) {
        Command_SetCounter cmd;
        cmd.set_counter_id(poisonId);
        cmd.set_value(value);
        ResponseContainer container(0);
        GameEventStorage ges;
        const auto code = players[0]->cmdSetCounter(cmd, container, ges);
        ges.sendToGame(game);
        return code;
    };
    ASSERT_EQ(setPoison(9), Response::RespOk);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 0);
    ASSERT_EQ(setPoison(10), Response::RespOk);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 1);
}
