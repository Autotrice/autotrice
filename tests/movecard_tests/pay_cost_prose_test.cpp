/** @file pay_cost_prose_test.cpp
 *  @brief The coded prose and typed cost fields Command_PayCost answers with: a shortfall, a restriction
 *         refusal and an X spell.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"cache", "Name:Test Cache\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"insta", "Name:Test Insta\nManaCost:G\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"tax", "Name:Test Tax\nTypes:Artifact\nS:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Amount$ 1\n"},
    {"xbolt", "Name:Test Xbolt\nManaCost:X R\nTypes:Instant\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"escp", "Name:Test Escp\nManaCost:R\nTypes:Instant\nK:Escape:1 R ExileFromGrave<5/Card.Other/other>\n"
             "A:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cache", "Test Insta", "Test Bolt", "Test Xbolt", "Test Tax", "Test Escp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PayCostProseTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
        game->turn().setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    return zone(player, to)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response_PayCost pay(const Server_Card *spell, int greenPayment = -1, int x = -1)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        if (greenPayment >= 0) {
            cmd.mutable_payment()->set_g(greenPayment);
            cmd.set_understands_restriction_refusal(true);
        }
        if (x >= 0) {
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
        Response_PayCost answer;
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            answer = *re;
        }
        return answer;
    }

    static void expectDetailsMatchLines(const Response_PayCost &out)
    {
        ASSERT_EQ(out.issue_details_size(), out.issues_size());
        for (int i = 0; i < out.issues_size(); ++i) {
            EXPECT_EQ(out.issue_details(i).text(), out.issues(i));
            EXPECT_FALSE(out.issue_details(i).code().empty()) << out.issues(i);
        }
        ASSERT_EQ(out.restriction_refusal_details_size(), out.restriction_refusals_size());
        for (int i = 0; i < out.restriction_refusals_size(); ++i) {
            EXPECT_EQ(out.restriction_refusal_details(i).text(), out.restriction_refusals(i));
        }
    }
};

TEST_F(PayCostProseTest, AShortfallIsCoded)
{
    const Response_PayCost out = pay(put(players[0], "Test Bolt", ZoneNames::STACK));
    expectDetailsMatchLines(out);
    ASSERT_GE(out.issue_details_size(), 1);
    EXPECT_EQ(out.issue_details(0).code(), "mana.pool_short");
    ASSERT_EQ(out.issue_details(0).args_size(), 1);
    EXPECT_EQ(out.issue_details(0).args(0), "1");
    EXPECT_EQ(out.issue_details(0).text(), "the pool is 1 mana short");
    EXPECT_EQ(out.cost(), "R");
    ASSERT_EQ(out.cost_parts_size(), 1);
    EXPECT_EQ(out.cost_parts(0).kind(), ServerInfo_CostPart::MANA);
    EXPECT_EQ(out.base_cost_parts_size(), 0) << "nothing adjusted the price";
    EXPECT_FALSE(out.has_x_cost());
}

TEST_F(PayCostProseTest, ARaisedCostSendsBothItsParts)
{
    put(players[0], "Test Tax", ZoneNames::TABLE);
    const Response_PayCost out = pay(put(players[0], "Test Bolt", ZoneNames::STACK));
    expectDetailsMatchLines(out);
    EXPECT_EQ(out.base_cost(), "R");
    ASSERT_EQ(out.base_cost_parts_size(), 1);
    EXPECT_EQ(out.base_cost_parts(0).text(), "{R}");
    ASSERT_EQ(out.cost_parts_size(), 1);
    EXPECT_EQ(out.cost_parts(0).text(), "{1}{R}");
}

TEST_F(PayCostProseTest, ARestrictionRefusalIsCoded)
{
    Server_Card *cache = put(players[0], "Test Cache", ZoneNames::TABLE);
    Command_TapForMana tap;
    tap.set_card_id(cache->getId());
    tap.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    tap.add_choice("G");
    ASSERT_EQ(players[0]->cmdTapForMana(tap, rc, ges), Response::RespOk);

    const Response_PayCost out = pay(put(players[0], "Test Insta", ZoneNames::STACK), 1);
    expectDetailsMatchLines(out);
    EXPECT_FALSE(out.paid());
    ASSERT_EQ(out.restriction_refusal_details_size(), 1);
    const auto &refusal = out.restriction_refusal_details(0);
    EXPECT_EQ(refusal.code(), "restriction.lot");
    ASSERT_EQ(refusal.args_size(), 5);
    EXPECT_EQ(refusal.args(0), "1");
    EXPECT_EQ(refusal.args(2), "Test Cache");
    EXPECT_NE(refusal.text().find("from Test Cache pays only for"), std::string::npos) << refusal.text();
}

TEST_F(PayCostProseTest, AnXSpellSaysSo)
{
    const Response_PayCost out = pay(put(players[0], "Test Xbolt", ZoneNames::STACK));
    expectDetailsMatchLines(out);
    EXPECT_TRUE(out.has_x_cost());
}

TEST_F(PayCostProseTest, AnXSpellWithXSentStillSaysSo)
{
    Server_Card *spell = put(players[0], "Test Xbolt", ZoneNames::STACK);
    const Response_PayCost out = pay(spell, -1, 3);
    expectDetailsMatchLines(out);
    EXPECT_TRUE(out.has_x_cost());
    EXPECT_EQ(out.x_paid(), 3);

    put(players[0], "Test Tax", ZoneNames::TABLE);
    const Response_PayCost taxed = pay(spell, -1, 3);
    expectDetailsMatchLines(taxed);
    EXPECT_TRUE(taxed.has_x_cost());
    EXPECT_EQ(taxed.x_paid(), 3);
}

TEST_F(PayCostProseTest, EscapeExileMissingUsesWordsInArgsAndText)
{
    Server_Card *card = put(players[0], "Test Escp", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::STACK),
                                   0, 0),
              Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);

    const Response_PayCost out = pay(spell);
    expectDetailsMatchLines(out);
    bool found = false;
    for (const auto &detail : out.issue_details()) {
        if (detail.code() == "cost.escape_exile_missing") {
            found = true;
            ASSERT_EQ(detail.args_size(), 1);
            EXPECT_EQ(detail.args(0), "Exile 5 other cards from your graveyard");
            EXPECT_EQ(detail.args(0).find('<'), std::string::npos);
            EXPECT_EQ(detail.text(), "Escape: not enough matching cards in your graveyard "
                                     "(Exile 5 other cards from your graveyard); exile the cards by hand");
        }
    }
    EXPECT_TRUE(found) << out.DebugString();
}

} // namespace
