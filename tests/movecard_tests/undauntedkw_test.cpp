/** @file undauntedkw_test.cpp
 *  @brief Undaunted keyword: Undaunted keyword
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"drain", "Name:Test Drain\nManaCost:4 U\nTypes:Sorcery\nK:Undaunted\nA:SP$ Draw | NumCards$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:4 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"grantor", "Name:Test Grantor\nManaCost:2 U\nTypes:Creature Advisor\nPT:2/2\nS:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Undaunted | Description$ Spells you control have undaunted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Drain", "main");
        deck.addCard("Test Plain", "main");
    }
    deck.addCard("Test Grantor", "main");
    deck.addCard("Test Grantor", "main");
    return deck.writeToString_Native().toStdString();
}

class UndauntedkwTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

TEST_F(UndauntedkwTest, CostsOneLessPerOpponent)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *drain = put(p, "Test Drain", ZoneNames::STACK);
    Server_Card *plain = put(p, "Test Plain", ZoneNames::STACK);
    ASSERT_NE(drain, nullptr);
    ASSERT_NE(plain, nullptr);
    auto price = [&](Server_Card *c) {
        Command_PayCost cmd;
        cmd.set_card_id(c->getId());
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? re->cost() : std::string("?");
    };
    EXPECT_EQ(price(drain), "2 U"); // two opponents: {4}{U} -> {2}{U}
    EXPECT_EQ(price(plain), "4 U"); // no keyword, no change
}

TEST_F(UndauntedkwTest, ConcededOpponentIsNotCounted)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *drain = put(p, "Test Drain", ZoneNames::STACK);
    ASSERT_NE(drain, nullptr);
    players[2]->setConceded(true); // CR 800.4a: a player who left the game is no longer an opponent
    Command_PayCost cmd;
    cmd.set_card_id(drain->getId());
    cmd.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(re->cost(), "3 U"); // one opponent left: {4}{U} -> {3}{U}
}

TEST_F(UndauntedkwTest, GrantedUndauntedCostsOneLessPerOpponent)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *grantor = put(p, "Test Grantor");
    ASSERT_NE(grantor, nullptr);
    Server_Card *plain = put(p, "Test Plain", ZoneNames::STACK);
    ASSERT_NE(plain, nullptr);
    auto price = [&](Server_Card *c) {
        Command_PayCost cmd;
        cmd.set_card_id(c->getId());
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? re->cost() : std::string("?");
    };
    EXPECT_EQ(price(plain), "2 U"); // granted Undaunted: {4}{U} -> {2}{U}
}

TEST_F(UndauntedkwTest, TwoGrantorsOfUndauntedAreLeftToThePayer)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Grantor"), nullptr);
    ASSERT_NE(put(p, "Test Grantor"), nullptr);
    Server_Card *plain = put(p, "Test Plain", ZoneNames::STACK);
    ASSERT_NE(plain, nullptr);
    Command_PayCost cmd;
    cmd.set_card_id(plain->getId());
    cmd.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    p->cmdPayCost(cmd, rc, ges);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    // CR 702.125b: two instances are cumulative, which the deduplicated granted list can't express, so the
    // payment is flagged for the payer to check.
    ASSERT_NE(re, nullptr);
    EXPECT_GT(re->issues_size(), 0);
}

} // namespace
