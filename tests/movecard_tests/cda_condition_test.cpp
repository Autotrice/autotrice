/** @file cda_condition_test.cpp
 *  @brief A characteristic-defining static (`CharacteristicDefining$ True | SetPower$ ... |
 *         Condition$ ...`) reads the same `StaticCondition` gate an additive or Set static does, so cards
 *         that switch base P/T by whose turn it is (or another board fact) stay automated.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

// Angry Mob: `CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | Condition$ PlayerTurn` paired with
// a second CDA line of `SetPower$ 2 | SetToughness$ 2 | Condition$ NotPlayerTurn` (CR 613.3f): exactly one
// applies, by whose turn it is.
const char *kAngryMob = "Name:Test Creature Alpha\nManaCost:2 W W\nTypes:Creature Human\nPT:2+*/2+*\n"
                        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | "
                        "Condition$ PlayerTurn\n"
                        "SVar:X:Count$Valid Swamp.OppCtrl/Plus.2\n"
                        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | SetToughness$ 2 | "
                        "Condition$ NotPlayerTurn\n";

// A single CDA line gated by Metalcraft, with no complementary line: below the threshold the printed `*/*`
// restores (the server has nothing else to show).
const char *kMetalcraftCda = "Name:Metalcraft Giant\nManaCost:3\nTypes:Artifact Creature Giant\nPT:*/*\n"
                             "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 4 | SetToughness$ 4 | "
                             "Condition$ Metalcraft\n";

const char *kArtifact = "Name:Test Artifact\nManaCost:1\nTypes:Artifact\n";
const char *kSwamp = "Name:Test Swamp\nTypes:Basic Land Swamp\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Creature Alpha", "Metalcraft Giant", "Test Artifact", "Test Artifact", "Test Artifact", "Test Swamp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CdaConditionTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addScript("angry_mob", kAngryMob);
        server.library.addScript("metalcraft_giant", kMetalcraftCda);
        server.library.addScript("artifact", kArtifact);
        server.library.addScript("swamp", kSwamp);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(CdaConditionTest, PlayerTurnSwitchesCdaBasePt)
{
    startGame();
    Server_Card *mob = put(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(mob, nullptr);
    ASSERT_NE(put(players[1], "Test Swamp", ZoneNames::TABLE), nullptr);

    game->turn().setActivePlayer(players[0]->getPlayerId());
    recompute();
    EXPECT_EQ(mob->getPT(), "3/3"); // PlayerTurn: X is one opponent Swamp plus 2

    game->turn().setActivePlayer(players[1]->getPlayerId());
    recompute();
    EXPECT_EQ(mob->getPT(), "2/2"); // NotPlayerTurn: the flat 2/2 line, whatever X would be
}

TEST_F(CdaConditionTest, UnmetGateWithNoFallbackLineRestoresPrinted)
{
    startGame();
    Server_Card *giant = put(players[0], "Metalcraft Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    recompute();
    EXPECT_EQ(giant->getPT(), QString()); // below Metalcraft: no CDA applies, printed */* stands

    for (const char *name : {"Test Artifact", "Test Artifact", "Test Artifact"}) {
        ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
    }
    recompute();
    EXPECT_EQ(giant->getPT(), "4/4"); // Metalcraft: 3+ artifacts, the gated CDA sets 4/4
}

} // namespace
