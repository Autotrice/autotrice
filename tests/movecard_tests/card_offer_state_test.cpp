/** @file card_offer_state_test.cpp
 *  @brief What an ability token stands for lives in a CardOfferState allocated only for offer tokens, and a
 *  snapshot and its delta carry it. Made-up cards.
 */

#include "../support/sanitizer.h"
#include "game/game_config.h"
#include "game/game_state_rules.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_trigger_event.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <vector>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace gamestate;

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

class CardOfferStateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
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
        DeckList deck;
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        for (int i = 0; i < 2; ++i) {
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

    Server_Card *put(Server_Player *player, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        CardToMove move;
        move.set_card_id(0); // the library addresses cards by position
        GameEventStorage ges;
        Server_CardZone *zone = player->getZones().value(to);
        EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, 0, 0), Response::RespOk);
        return zone->getCards().last();
    }
};

TEST_F(CardOfferStateTest, NonTokenHasNoOfferState)
{
    Server_Card *first = put(players[0], ZoneNames::TABLE);
    Server_Card *second = put(players[0], ZoneNames::TABLE);
    EXPECT_EQ(&first->offer(), &second->offer()) << "both read the shared empty state";
    ASSERT_TRUE(GameStateSnapshot::capture(game).restore(game));
    EXPECT_EQ(&first->offer(), &second->offer()) << "a restore allocates nothing";
}

TEST_F(CardOfferStateTest, SnapshotCopiesOfferState)
{
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *token = put(players[0], ZoneNames::TABLE);
    const GameStateSnapshot plain = GameStateSnapshot::capture(game);
    token->setOfferedTrigger(2, source);
    token->setOfferedTriggerSvar(QStringLiteral("First"));
    const GameStateSnapshot offered = GameStateSnapshot::capture(game);
    token->setOfferedTriggerSvar(QStringLiteral("Second"));

    ASSERT_TRUE(offered.restore(game));
    EXPECT_EQ(token->getOfferedTriggerSvar(), QStringLiteral("First"));
    EXPECT_EQ(token->getOfferedTriggerSource(), source);
    ASSERT_TRUE(plain.restore(game));
    EXPECT_FALSE(token->isOfferedTrigger());
    EXPECT_EQ(&token->offer(), &source->offer()) << "the state is dropped with the offer";
}

TEST_F(CardOfferStateTest, DeltaReconcilesOfferQueue)
{
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *token = put(players[0], ZoneNames::TABLE);
    token->setOfferedTrigger(0, source);
    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    OfferedMember member;
    member.source = source;
    token->appendOfferedMember(member);
    const GameStateDelta delta = GameStateDelta::diff(before, GameStateSnapshot::capture(game));

    ASSERT_TRUE(delta.apply(game));
    EXPECT_TRUE(token->getOfferedQueue().isEmpty());
    token->appendOfferedMember(member);
    QString reason;
    ASSERT_TRUE(delta.reconcile(game, &reason)) << reason.toStdString();
    EXPECT_TRUE(token->getOfferedQueue().isEmpty());
}

} // namespace
