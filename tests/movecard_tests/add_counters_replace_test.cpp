/** @file add_counters_replace_test.cpp
 *  @brief addCounters applies the counter replacements itself, once.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"cub", "Name:Test Cub\nManaCost:2\nTypes:Creature Golem\nPT:0/0\nK:etbCounter:P1P1:2\n"},
    {"scales", "Name:Hardened Scales\n"
               "ManaCost:G\n"
               "Types:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ more.\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Cub", "main");
    deck.addCard("Hardened Scales", "main");
    return deck.writeToString_Native().toStdString();
}

class AddCountersReplaceTest
    : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    /// Takes the first card called @p name from hand or library to the battlefield with a client's MoveCard command,
    /// so the server applies its enters-the-battlefield replacements.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && !inHand; ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(moved)) {
                        inHand = moved;
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int gapsOf(Server_Game *game)
{
    int total = 0;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        total += gap.count;
    }
    return total;
}

TEST_F(AddCountersReplaceTest, AddCountersAppliesTheReplacementItself)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Hardened Scales"), nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    // CR 614.1, 122.6: the caller passes what the effect says; Hardened Scales makes it one more.
    EXPECT_EQ(effecthandlers::addCounters(ges, players[0], table, bear, "P1P1", 2), 3);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 3);
}

TEST_F(AddCountersReplaceTest, AnAmountAlreadyReplacedIsNotReplacedTwice)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Hardened Scales"), nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    EXPECT_EQ(effecthandlers::addCounters(ges, players[0], table, bear, "P1P1", 3, nullptr, nullptr, true, false, true),
              3);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 3);
}

TEST_F(AddCountersReplaceTest, AnEntersWithCounterIsReplacedOnce)
{
    startGame();
    ASSERT_NE(put(players[0], "Hardened Scales"), nullptr);
    Server_Card *cub = put(players[0], "Test Cub");
    ASSERT_NE(cub, nullptr);
    EXPECT_EQ(cub->getCounter(cub->counterIdForType("P1P1")), 3);
}

} // namespace
