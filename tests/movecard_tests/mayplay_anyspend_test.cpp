/** @file mayplay_anyspend_test.cpp
 *  @brief MayPlay spend-as-any-color (MaySpendManaAsAnyColor$ True) pays a cost across colors;
 * a plain MayPlay line does not. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"anycrypt",
     "Name:Test Any Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.YouOwn+nonLand | "
     "AffectedZone$ Graveyard | MayPlay$ True | MaySpendManaAsAnyColor$ True\n"},
    {"plaincrypt", "Name:Test Plain Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ "
                   "Card.YouOwn+nonLand | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"giant", "Name:Test Giant\nManaCost:R R\nTypes:Creature Giant\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Any Crypt", "Test Plain Crypt", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MayplayAnyspendTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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
};

static Server_Counter *counter(Server_Player *player, const QString &name)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            return c;
        }
    }
    return nullptr;
}

// MaySpendManaAsAnyColor$ True on a MayPlay static lets green mana pay a red cost, and undo restores the pool.
TEST_F(MayplayAnyspendTest, AnyColorPermissionLetsGreenPayRed)
{
    startGame();
    Server_Player *p = players[0];
    game->turn().setActivePhase(3);
    put(p, "Test Any Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Counter *g = counter(p, "g");
    ASSERT_NE(g, nullptr);
    (void)g->setCount(2);
    ASSERT_EQ(g->getCount(), 2);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    CardToMove move;
    move.set_card_id(giant->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::STACK), 0, 0), Response::RespOk);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    Command_PayCost cmd;
    cmd.set_card_id(giant->getId());
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges2), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_TRUE(re->paid());
    EXPECT_EQ(g->getCount(), 0);
    GameEventStorage undo;
    Command_UndoMana um;
    ResponseContainer rc2(0);
    ASSERT_EQ(p->cmdUndoMana(um, rc2, undo), Response::RespOk);
    EXPECT_EQ(g->getCount(), 2);
}

// A plain MayPlay line gives no color freedom: green does not pay red, and the refusal changes nothing.
TEST_F(MayplayAnyspendTest, PlainPermissionDoesNotPayAcrossColors)
{
    startGame();
    Server_Player *p = players[0];
    game->turn().setActivePhase(3);
    put(p, "Test Plain Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Counter *g = counter(p, "g");
    ASSERT_NE(g, nullptr);
    (void)g->setCount(2);
    ASSERT_EQ(g->getCount(), 2);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    CardToMove move;
    move.set_card_id(giant->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::STACK), 0, 0), Response::RespOk);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    Command_PayCost cmd;
    cmd.set_card_id(giant->getId());
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges2), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    EXPECT_TRUE(!re || !re->paid());
    EXPECT_EQ(g->getCount(), 2);
}

} // namespace
