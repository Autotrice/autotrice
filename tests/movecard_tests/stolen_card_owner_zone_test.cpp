/** @file stolen_card_owner_zone_test.cpp
 *  @brief CR 400.3: a stolen permanent that leaves the battlefield for a hand, library or graveyard goes to its
 *         owner's, not its controller's.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

namespace
{

class QuietRng : public RNG_Abstract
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
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StolenCardOwnerZoneTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
                          .automateCardEffects = true};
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// A bear from the top of @p player's library, put onto their battlefield.
    static Server_Card *bearOnTable(Server_Player *player)
    {
        CardToMove fromDeck;
        fromDeck.set_card_id(0); // a library position
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&fromDeck}, zone(player, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCards().first();
    }

    /// A's bear, put onto A's battlefield and then taken over by B (the control change a Control Magic makes).
    Server_Card *stolenBear()
    {
        Server_Card *onTable = bearOnTable(players[0]);
        GameEventStorage ges;
        CardToMove steal;
        steal.set_card_id(onTable->getId());
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&steal},
                                       zone(players[1], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
        return zone(players[1], ZoneNames::TABLE)->getCards().first();
    }

    /// The controller (B) moves the stolen card to B's own @p zoneName, as the client's drag or a bounce does.
    Response::ResponseCode controllerMoves(Server_Card *card, const char *zoneName, int x = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[1]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[1]->getPlayerId());
        cmd->set_target_zone(zoneName);
        cmd->set_x(x);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[1]->processGameCommand(command, rc, ges);
    }
};

TEST_F(StolenCardOwnerZoneTest, BouncedStolenPermanentGoesToItsOwnersHand)
{
    Server_Card *bear = stolenBear();
    const int ownerHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int controllerHand = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(controllerMoves(bear, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), ownerHand + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), controllerHand);
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(StolenCardOwnerZoneTest, TuckedStolenPermanentGoesToItsOwnersLibrary)
{
    Server_Card *bear = stolenBear();
    const int ownerDeck = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int controllerDeck = zone(players[1], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(controllerMoves(bear, ZoneNames::DECK, 0), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), ownerDeck + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), controllerDeck);
}

TEST_F(StolenCardOwnerZoneTest, DestroyedStolenPermanentGoesToItsOwnersGraveyard)
{
    Server_Card *bear = stolenBear();
    ASSERT_EQ(controllerMoves(bear, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(StolenCardOwnerZoneTest, OwnCardStillGoesToItsControllersZone)
{
    Server_Card *onTable = bearOnTable(players[1]);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int otherHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(controllerMoves(onTable, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), otherHand);
}

} // namespace
