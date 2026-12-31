/** @file fix_3135_chosen_player_pt_test.cpp
 *  @brief #3135: a P/T static that counts `Creature.ChosenCtrl` reads the player the permanent chose, so a
 *         characteristic-defining `*`/`*` of "creatures the chosen player controls, plus one" is computed.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The shared `RNG_Abstract *rng = nullptr;` comes from movecard_rng.cpp (grouped test suite).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kOrder =
    "Name:Test Order\nManaCost:2\nTypes:Creature Knight\nPT:*/*\n"
    "S:Mode$ Continuous | EffectZone$ All | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
    "SVar:X:Count$Valid Creature.ChosenCtrl/Plus.1\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Order", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenPlayerPtTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addScript("order", kOrder);
        server.library.addScript("bear", kBear);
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
                move.set_card_id(i);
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

} // namespace

/// The chosen player's creatures count (Lost Order of Jarkeld's shape): 2 bears + 1 = 3/3, then 3 + 1 = 4/4.
TEST_F(ChosenPlayerPtTest, BattlefieldCountOfChosenPlayersCreaturesSetsPt)
{
    startGame();
    Server_Card *order = put(players[0], "Test Order", ZoneNames::TABLE);
    ASSERT_NE(order, nullptr);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    order->setChosenPlayerId(players[1]->getPlayerId());
    recompute();
    EXPECT_EQ(order->getPT(), "3/3");
    put(players[1], "Test Bear", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(order->getPT(), "4/4");
}
