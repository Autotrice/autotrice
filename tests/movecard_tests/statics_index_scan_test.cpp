/** @file statics_index_scan_test.cpp
 *  @brief The static index (#4654): cant-action and life-lock scans see a permanent that entered after the index was
 * built.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_life_statics.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{
// Defined in server_abstract_player.cpp; no header declares it.
bool changeController(Server_Game *game,
                      Server_Card *card,
                      Server_Player *to,
                      GameEventStorage &ges,
                      bool allowAttached);
} // namespace serverrules

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"lock", "Name:Test Lock\nManaCost:8\nTypes:Artifact\nS:Mode$ CantChangeLife | ValidPlayer$ You\n"},
    {"crown", "Name:Test Crown\nManaCost:2\nTypes:Artifact\nS:Mode$ CantBecomeMonarch | ValidPlayer$ You\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lock", "Test Crown"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticsIndexScanTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .commander = false});
    }

    /// Moves the first card called @p name from the library to the battlefield.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

} // namespace

// A static printed by a permanent that entered this turn, after an earlier read in the same scope built the index.
TEST_F(StaticsIndexScanTest, LifeLockSeesAPermanentThatEnteredAfterTheIndexWasBuilt)
{
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_TRUE(serverrules::canGainLife(players[0])); // builds the index: no lock yet
    enter(players[0], "Test Lock");
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    EXPECT_FALSE(serverrules::canLoseLife(players[0]));
    EXPECT_TRUE(serverrules::canGainLife(players[1]));
}

TEST_F(StaticsIndexScanTest, CantActionScanSeesAPermanentThatEnteredAfterTheIndexWasBuilt)
{
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_TRUE(serverrules::canBecomeMonarch(players[0]));
    enter(players[0], "Test Crown");
    EXPECT_FALSE(serverrules::canBecomeMonarch(players[0]));
    EXPECT_TRUE(serverrules::canBecomeMonarch(players[1]));
}

// A face-down permanent's static is not live; turning it face up makes it count.
TEST_F(StaticsIndexScanTest, FaceDownPermanentIsIgnoredUntilTurnedFaceUp)
{
    serverrules::BoardEvalScope scope(game, server.library);
    Server_Card *lock = enter(players[0], "Test Lock");
    ASSERT_NE(lock, nullptr);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    lock->setFaceDown(true);
    serverrules::invalidateActiveEvalCache(game);
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
    lock->setFaceDown(false);
    serverrules::invalidateActiveEvalCache(game);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
}

// Phasing out stops a lock applying and phasing in restores it, with the index built before each change. The index
// is built while the lock is phased out, so a stale one would miss it once it phases back in.
TEST_F(StaticsIndexScanTest, PhasingOutRemovesTheLockAndPhasingInRestoresIt)
{
    serverrules::BoardEvalScope scope(game, server.library);
    Server_Card *lock = enter(players[0], "Test Lock");
    ASSERT_NE(lock, nullptr);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    GameEventStorage ges;
    phasing::phaseOut(ges, lock);
    EXPECT_TRUE(serverrules::canGainLife(players[0])); // builds the index with the lock phased out
    phasing::phaseIn(ges, lock);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    phasing::phaseOut(ges, lock);
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
}

// A permanent that leaves the battlefield stops applying, with the index built while it was there.
TEST_F(StaticsIndexScanTest, LockThatLeftTheBattlefieldNoLongerApplies)
{
    serverrules::BoardEvalScope scope(game, server.library);
    Server_Card *lock = enter(players[0], "Test Lock");
    ASSERT_NE(lock, nullptr);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(lock->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
}

// A token created with a life lock in an open scope: cmdCreateToken puts it on the battlefield without a move.
TEST_F(StaticsIndexScanTest, TokenWithALifeLockCreatedInAnOpenScopeApplies)
{
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_TRUE(serverrules::canGainLife(players[0])); // builds the index: no lock yet
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Test Lock");
    cmd.set_destroy_on_zone_change(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateToken(cmd, rc, ges), Response::RespOk);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    EXPECT_TRUE(serverrules::canGainLife(players[1]));
}

// A lock that changes control in an open scope follows its new controller.
TEST_F(StaticsIndexScanTest, LockThatChangesControllerFollowsItsNewController)
{
    serverrules::BoardEvalScope scope(game, server.library);
    Server_Card *lock = enter(players[0], "Test Lock");
    ASSERT_NE(lock, nullptr);
    EXPECT_FALSE(serverrules::canGainLife(players[0])); // builds the index naming player 0
    EXPECT_TRUE(serverrules::canGainLife(players[1]));
    GameEventStorage ges;
    ASSERT_TRUE(serverrules::changeController(game, lock, players[1], ges, false));
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
    EXPECT_FALSE(serverrules::canGainLife(players[1]));
}
