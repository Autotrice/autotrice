/** @file etb_tapped_global_test.cpp
 *  @brief C2b: ETBTapped, ETBUntapped and LandTapped: C2b: ETBTapped, ETBUntapped and LandTapped
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Artifact Creature Construct\nPT:1/1\n"
               "R:Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | IsPresent$ Card.Self+tapped | "
               "ReplaceWith$ ETBTapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"
               "R:Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | IsPresent$ Card.Self+untapped | "
               "ReplaceWith$ ETBUntapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"nightland", "Name:Test Nightland\nTypes:Land\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
                  "ReplacementResult$ Updated\n"
                  "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPlayerTurn$ False\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Warden", "main");
    deck.addCard("Test Nightland", "main");
    return deck.writeToString_Native().toStdString();
}

class EtbTappedGlobalTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves a card called @p name onto the battlefield (drawing it from the library first) as a client's
    /// Command_MoveCard would, so the enter replacements run.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                Server_Card *c = cards[i];
                if (!card && c->getName() == name) {
                    card = c;
                    if (qstrcmp(from, ZoneNames::DECK) == 0) {
                        GameEventStorage drawGes;
                        CardToMove toHand;
                        toHand.set_card_id(i); // library ids are positions
                        EXPECT_EQ(player->moveCard(drawGes, zone(player, from), {&toHand},
                                                   zone(player, ZoneNames::HAND), 0, 0),
                                  Response::RespOk);
                    }
                }
            }
        }
        if (card && card->getZone() != zone(player, ZoneNames::HAND)) {
            card = nullptr;
            for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
                if (c->getName() == name) {
                    card = c;
                }
            }
        }
        if (!card) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(int(player->processGameCommand(command, rc, ges)), int(Response::RespOk));
        return zone(player, ZoneNames::TABLE)->getCards().last();
    }
};

TEST_F(EtbTappedGlobalTest, HolderTappedMakesOthersEnterTapped)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden");
    ASSERT_NE(warden, nullptr);
    EXPECT_FALSE(warden->getTapped()); // does not apply to itself
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->getTapped()); // holder untapped: others enter untapped
    warden->setTapped(true);
    Server_Card *bear2 = put(players[1], "Test Bear");
    ASSERT_NE(bear2, nullptr);
    EXPECT_TRUE(bear2->getTapped());
}

TEST_F(EtbTappedGlobalTest, NotYourTurnLandEntersTappedOnlyOffTurn)
{
    startGame();
    const int active = game->turn().getActivePlayer();
    for (Server_Player *player : players) {
        Server_Card *land = put(player, "Test Nightland");
        ASSERT_NE(land, nullptr);
        EXPECT_EQ(land->getTapped(), player->getPlayerId() != active)
            << "player " << player->getPlayerId() << " active " << active << " name " << land->getName().toStdString();
    }
}

} // namespace
