/** @file targets_many_zone_all_test.cpp
 *  @brief ChangeZoneAll with TargetMin$/TargetMax$ above 1: each target player's zone in turn, undone as one unit.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"exile2", "Name:Test Exile Two\nManaCost:2 U\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | ChangeType$ Card | "
               "Origin$ Graveyard | Destination$ Exile\n"},
    {"cardtgt", "Name:Test Card Targets\nManaCost:2 U\nTypes:Sorcery\n"
                "A:SP$ ChangeZoneAll | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | ChangeType$ Card | "
                "Origin$ Graveyard | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Exile Two", "main");
    deck.addCard("Test Card Targets", "main");
    return deck.writeToString_Native().toStdString();
}

class TargetsManyZoneAllTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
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

static int count(Server_Player *player, const char *name)
{
    return int(player->getZones().value(name)->getCards().size());
}

TEST_F(TargetsManyZoneAllTest, EachTargetPlayersGraveyardIsExiledAndUndoRestoresBoth)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Exile Two", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    for (int i : {1, 2}) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[i]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    GameEventStorage ges;
    const Response::ResponseCode rc = resolve(players[0], spell, ges);
    ASSERT_EQ(rc, Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1 + 1); // own bear stays; the resolved spell lands here
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 2);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 2);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 0);
}

TEST_F(TargetsManyZoneAllTest, CardTargetsStayManual)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Card Targets", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
}

} // namespace
