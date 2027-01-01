/** @file live_players_helpers_test.cpp
 *  @brief The shared "who is still in the game" helpers (CR 800.4a: a player who left is no longer counted): the const
 * livePlayers overload, liveOpponents, hasMostLife, and a scan that used to walk a conceded player's cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

class LivePlayersHelpersTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, FakeServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        MoveCardTestBase::SetUp();
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        DeckList deck;
        for (int i = 0; i < 40; ++i) {
            deck.addCard("Forest", "main");
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
    }

    void concede(Server_Player *player)
    {
        GameEventStorage ges;
        Command_Concede cmd;
        ASSERT_EQ(player->cmdConcede(cmd, rc, ges), Response::RespOk);
        ASSERT_TRUE(player->getConceded());
    }

    void setLife(Server_Player *player, int life)
    {
        GameEventStorage ges;
        player->changeLife(life - player->getLifeTotal(), ges);
        ASSERT_EQ(player->getLifeTotal(), life);
    }
};

TEST_F(LivePlayersHelpersTest, ConstOverloadSkipsAConcededPlayer)
{
    const Server_Game *constGame = game;
    EXPECT_EQ(serverrules::livePlayers(constGame).size(), 3);
    players[2]->setConceded(true);
    const QList<Server_Player *> live = serverrules::livePlayers(constGame);
    ASSERT_EQ(live.size(), 2);
    EXPECT_FALSE(live.contains(players[2]));
    EXPECT_EQ(live, serverrules::livePlayers(game));
}

TEST_F(LivePlayersHelpersTest, LiveOpponentsExcludeAConcededPlayer)
{
    EXPECT_EQ(serverrules::liveOpponents(game, players[0]).size(), 2);
    players[1]->setConceded(true);
    const QList<Server_Player *> opponents = serverrules::liveOpponents(game, players[0]);
    ASSERT_EQ(opponents.size(), 1);
    EXPECT_EQ(opponents.first(), players[2]);
}

TEST_F(LivePlayersHelpersTest, MostLifeIgnoresAConcededPlayerAndCountsATie)
{
    setLife(players[0], 20);
    setLife(players[1], 30);
    setLife(players[2], 20);
    EXPECT_FALSE(serverrules::hasMostLife(game, players[0]));
    EXPECT_TRUE(serverrules::hasMostLife(game, players[1]));
    players[1]->setConceded(true); // the leader left the game, so the tied seats now hold the most
    EXPECT_TRUE(serverrules::hasMostLife(game, players[0]));
    EXPECT_TRUE(serverrules::hasMostLife(game, players[2]));
    setLife(players[2], 21);
    EXPECT_FALSE(serverrules::hasMostLife(game, players[0]));
}

// BUG fixed: delayedOfferPending walked every seat's stack, so an offer left on a conceded player's stack kept a
// delayed trigger pending forever.
TEST_F(LivePlayersHelpersTest, DelayedOfferOnAConcededPlayersStackIsNotPending)
{
    Server_CardZone *deck = players[1]->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage ges;
    Server_CardZone *stack = players[1]->getZones().value(ZoneNames::STACK);
    ASSERT_EQ(players[1]->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
    Server_Card *offer = stack->getCards().last();
    offer->setOfferedTrigger(rules::effectTriggerOfferIndex(7, 0), nullptr);
    EXPECT_TRUE(game->delayedOfferPending(7));
    players[1]->setConceded(true);
    EXPECT_FALSE(game->delayedOfferPending(7));
}

} // namespace
