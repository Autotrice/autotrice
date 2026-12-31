/** @file fix_4649_zone_change_reset_test.cpp
 *  @brief #4649: a card that changes zones is a new object (CR 400.7). What its last cast paid and a draw planned for
 *  its last entry do not carry over to it.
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

class ZoneChangeResetTest : public ::testing::Test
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
    Server_CardZone table{&player, ZoneNames::TABLE, true, ServerInfo_Zone::PublicZone};
    Server_Card *card = nullptr;

    void SetUp() override
    {
        card = new Server_Card({"Grizzly Bears", "bears"}, player.newCardId(), 0, 0);
        table.insertCard(card, 0, 0);
    }

    /// The card as its last cast paid for it: the mana spent, and that spend matching the printed cost.
    void paid()
    {
        card->setManaSpent({2, 0}); // two mana of one kind
        card->setSpendMatchesPrintedCost(true);
    }
};

} // namespace

// CR 400.7: a permanent that dies is a new object in the graveyard; what its cast paid is gone with manaSpent.
TEST_F(ZoneChangeResetTest, LeavingTheBattlefieldForgetsThatTheSpendMatchedThePrintedCost)
{
    paid();
    card->resetOnZoneChange(ZoneNames::TABLE, ZoneNames::GRAVE, true);
    EXPECT_TRUE(card->getManaSpent().isEmpty());
    EXPECT_FALSE(card->getSpendMatchesPrintedCost());
}

// CR 400.7 and CR 601.2h: a card cast again is paid for again.
TEST_F(ZoneChangeResetTest, ANewCastForgetsThatTheLastSpendMatchedThePrintedCost)
{
    paid();
    card->resetOnZoneChange(ZoneNames::HAND, ZoneNames::STACK, true);
    EXPECT_TRUE(card->getManaSpent().isEmpty());
    EXPECT_FALSE(card->getSpendMatchesPrintedCost());
}

// A spell that resolves into a permanent keeps what was paid for it (Count$xColorPaid reads it on the battlefield).
TEST_F(ZoneChangeResetTest, ResolvingOntoTheBattlefieldKeepsThePayment)
{
    paid();
    card->resetOnZoneChange(ZoneNames::STACK, ZoneNames::TABLE, false);
    EXPECT_EQ(card->getManaSpent().size(), 2);
    EXPECT_TRUE(card->getSpendMatchesPrintedCost());
}

// CR 400.7: a random number drawn while planning one entry is not the next object's.
TEST_F(ZoneChangeResetTest, AZoneChangeDropsADrawPlannedForTheLastEntry)
{
    card->setPendingEnterDraw(4);
    card->resetOnZoneChange(ZoneNames::TABLE, ZoneNames::GRAVE, true);
    EXPECT_FALSE(card->getPendingEnterDraw().has_value());
}

// A move within the same zone (a reposition) is not a zone change: the planned draw stays.
TEST_F(ZoneChangeResetTest, ARepositionKeepsThePlannedDraw)
{
    card->setPendingEnterDraw(4);
    card->resetOnZoneChange(ZoneNames::TABLE, ZoneNames::TABLE, false);
    ASSERT_TRUE(card->getPendingEnterDraw().has_value());
    EXPECT_EQ(*card->getPendingEnterDraw(), 4);
}

// resetState() makes a new object as far as the rules are concerned: no planned draw.
TEST_F(ZoneChangeResetTest, AResetDropsThePlannedDraw)
{
    card->setPendingEnterDraw(4);
    card->resetState();
    EXPECT_FALSE(card->getPendingEnterDraw().has_value());
}
