/** @file deck_foil_test.cpp
 *  @brief DECK-FOIL (webatrice#287): a foil card's finish goes to players with its name: in its card info and move
 *  and draw events, never while it is face down.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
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

class DeckFoilTest : public ::testing::Test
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
        card->setFoil("galaxy");
        hand.insertCard(card, 0, 0);
    }

    // Moves the card and returns the move event that was queued for it.
    Event_MoveCard move(Server_CardZone *from, Server_CardZone *to, bool faceDown = false)
    {
        CardToMove toMove;
        toMove.set_card_id(card->getId());
        toMove.set_face_down(faceDown);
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

TEST_F(DeckFoilTest, AFoilCardShowsItsFinishWithItsName)
{
    ServerInfo_Card inHand;
    card->getInfo(&inHand);
    EXPECT_EQ(inHand.foil(), "galaxy");

    const Event_MoveCard played = move(&hand, &table);
    EXPECT_EQ(played.new_card_foil(), "galaxy");
    EXPECT_EQ(card->getFoil(), "galaxy"); // the card keeps it wherever it goes
}

TEST_F(DeckFoilTest, AFaceDownCardDoesNotGiveAwayItsFinish)
{
    move(&hand, &table, true);
    ASSERT_TRUE(card->getFaceDown());
    ServerInfo_Card info;
    card->getInfo(&info);
    EXPECT_FALSE(info.has_foil());
}

TEST_F(DeckFoilTest, ANonFoilCardSendsNoFinish)
{
    card->setFoil(QString());
    ServerInfo_Card info;
    card->getInfo(&info);
    EXPECT_FALSE(info.has_foil());
    EXPECT_FALSE(move(&hand, &table).has_new_card_foil());
}

TEST_F(DeckFoilTest, ADrawnFoilCardShowsItsFinishOnlyToItsPlayer)
{
    Server_Player drawer{&game, 2, user, false, nullptr};
    auto *library = new Server_CardZone(&drawer, ZoneNames::DECK, false, ServerInfo_Zone::HiddenZone);
    drawer.addZone(library);
    drawer.addZone(new Server_CardZone(&drawer, ZoneNames::HAND, false, ServerInfo_Zone::PrivateZone));
    auto *foil = new Server_Card({"Plains", "plains"}, drawer.newCardId(), 0, 0);
    foil->setFoil("halo");
    library->insertCard(foil, -1, 0);
    library->insertCard(new Server_Card({"Plains", "plains"}, drawer.newCardId(), 0, 0), -1, 0);

    GameEventStorage ges;
    ASSERT_EQ(drawer.drawCards(ges, 2), Response::RespOk);
    int toDrawer = 0;
    int toOthers = 0;
    for (const auto *item : ges.getGameEventList()) {
        if (!item->getGameEvent().HasExtension(Event_DrawCards::ext)) {
            continue;
        }
        const Event_DrawCards &event = item->getGameEvent().GetExtension(Event_DrawCards::ext);
        if (event.cards_size() == 0) {
            ++toOthers;
            continue;
        }
        ++toDrawer;
        ASSERT_EQ(event.cards_size(), 2);
        EXPECT_EQ(event.cards(0).foil(), "halo");
        EXPECT_FALSE(event.cards(1).has_foil());
    }
    EXPECT_EQ(toDrawer, 1);
    EXPECT_EQ(toOthers, 1);
}

} // namespace
