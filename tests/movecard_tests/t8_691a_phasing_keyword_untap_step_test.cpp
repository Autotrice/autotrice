/** @file t8_691a_phasing_keyword_untap_step_test.cpp
 *  @brief The Phasing keyword: a permanent with it phases out at its controller's untap step (and phases in the next).
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"drake", "Name:Test Drake\nManaCost:3 U\nTypes:Creature Drake\nPT:4/4\nK:Flying\nK:Phasing\n"},
    {"cloak", "Name:Test Cloak\nManaCost:1\nTypes:Artifact Equipment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Cloak", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Drake", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Response::ResponseCode nextTurnOf(Server_Player *player)
{
    GameCommand command;
    command.MutableExtension(Command_NextTurn::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

class KeywordPhasingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

TEST_F(KeywordPhasingTest, ItPhasesOutAtItsControllersUntapStepAndInAtTheNext)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *mine = players[active];
    Server_Player *other = players[1 - active];
    Server_Card *drake = put(mine, "Test Drake", ZoneNames::TABLE);
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = put(mine, "Test Cloak", ZoneNames::TABLE);
    Server_Card *theirs = put(other, "Test Drake", ZoneNames::TABLE);
    cloak->setParentCard(drake);
    ASSERT_NE(drake, nullptr);
    ASSERT_NE(theirs, nullptr);
    ASSERT_EQ(nextTurnOf(mine), Response::RespOk); // the opponent's untap step: theirs phases out, mine stays
    EXPECT_FALSE(drake->getPhasedOut());
    EXPECT_TRUE(theirs->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOutIndirectly());
    ASSERT_EQ(nextTurnOf(other), Response::RespOk); // my untap step: mine phases out with its attachment
    EXPECT_TRUE(drake->getPhasedOut());
    EXPECT_FALSE(drake->getPhasedOutIndirectly());
    EXPECT_TRUE(cloak->getPhasedOut());
    EXPECT_TRUE(cloak->getPhasedOutIndirectly());
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(theirs->getPhasedOut());           // not their turn: it stays out
    ASSERT_EQ(nextTurnOf(mine), Response::RespOk); // their next untap step: theirs phases in, not out again
    EXPECT_FALSE(theirs->getPhasedOut());
    EXPECT_TRUE(drake->getPhasedOut());
    ASSERT_EQ(nextTurnOf(other), Response::RespOk); // my next untap step: it phases in and does not phase out again
    EXPECT_FALSE(drake->getPhasedOut());
    EXPECT_FALSE(cloak->getPhasedOut());
}

TEST_F(KeywordPhasingTest, AutomationOffLeavesItIn)
{
    startGame(false);
    const int active = game->getActivePlayer();
    Server_Card *drake = put(players[active], "Test Drake", ZoneNames::TABLE);
    ASSERT_EQ(nextTurnOf(players[active]), Response::RespOk);
    ASSERT_EQ(nextTurnOf(players[1 - active]), Response::RespOk);
    EXPECT_FALSE(drake->getPhasedOut());
}

} // namespace
