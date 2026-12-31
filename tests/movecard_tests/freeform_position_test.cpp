/** @file freeform_position_test.cpp
 *  @brief FREEFORM: a battlefield move can carry the card's freeform position, which the card keeps,
 *  reports in its info and the move event, and loses on any move that doesn't carry one.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

class FreeformPositionTest : public ::testing::Test
{
protected:
    ServerInfo_User user;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    GameConfig config{.creatorInfo = user,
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
                      .startingLifeTotal = 20,
                      .shareDecklistsOnLoad = false};
    Server_Game game{config, &room};
    Server_AbstractPlayer player{&game, 1, user, false, nullptr};
    Server_CardZone hand{&player, ZoneNames::HAND, false, ServerInfo_Zone::PublicZone};
    Server_CardZone table{&player, ZoneNames::TABLE, true, ServerInfo_Zone::PublicZone};
    Server_CardZone grave{&player, ZoneNames::GRAVE, false, ServerInfo_Zone::PublicZone};
    Server_Card *card = nullptr;

    void SetUp() override
    {
        card = new Server_Card({"Grizzly Bears", "bears"}, player.newCardId(), 0, 0);
        hand.insertCard(card, 0, 0);
    }

    // Moves the card and returns the move event that was queued for it.
    Event_MoveCard move(Server_CardZone *from, Server_CardZone *to, int freeX = -1, int freeY = -1)
    {
        CardToMove toMove;
        toMove.set_card_id(card->getId());
        if (freeX >= 0) {
            toMove.set_free_x(freeX);
            toMove.set_free_y(freeY);
        }
        GameEventStorage ges;
        EXPECT_EQ(player.moveCard(ges, from, {&toMove}, to, 0, 1, false, false, false), Response::RespOk);
        Event_MoveCard result;
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_MoveCard::ext)) {
                result = item->getGameEvent().GetExtension(Event_MoveCard::ext);
            }
        }
        return result;
    }
};

TEST_F(FreeformPositionTest, PlayedCardKeepsAndReportsItsFreePosition)
{
    const Event_MoveCard event = move(&hand, &table, 250, 600);
    EXPECT_EQ(card->getFreeX(), 250);
    EXPECT_EQ(card->getFreeY(), 600);
    EXPECT_EQ(event.free_x(), 250);
    EXPECT_EQ(event.free_y(), 600);
    EXPECT_EQ(event.y(), 1); // the grid move still happens for clients without freeform

    ServerInfo_Card info;
    card->getInfo(&info);
    EXPECT_EQ(info.free_x(), 250);
    EXPECT_EQ(info.free_y(), 600);
}

TEST_F(FreeformPositionTest, PositionIsClampedToTheBattlefield)
{
    move(&hand, &table, 4000, 20);
    EXPECT_EQ(card->getFreeX(), 1000);
    EXPECT_EQ(card->getFreeY(), 20);
    move(&table, &table, 30, 0);
    EXPECT_EQ(card->getFreeX(), 30);
    EXPECT_EQ(card->getFreeY(), 0);
}

TEST_F(FreeformPositionTest, MoveWithoutPositionOrOffTheBattlefieldClearsIt)
{
    move(&hand, &table, 100, 100);
    const Event_MoveCard gridMove = move(&table, &table);
    EXPECT_FALSE(card->hasFreePosition());
    EXPECT_FALSE(gridMove.has_free_x());

    move(&table, &table, 300, 300);
    move(&table, &grave, 500, 500);
    EXPECT_FALSE(card->hasFreePosition());
    ServerInfo_Card info;
    card->getInfo(&info);
    EXPECT_FALSE(info.has_free_x());
}

} // namespace
