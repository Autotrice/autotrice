/** @file power_up_test.cpp
 *  @brief `PowerUp$ True`: an activated ability activates at most once per battlefield stay, and is cheaper by the
 *         card's own mana cost while it is summoning sick. Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"powered", "Name:Test Powered\nManaCost:2\nTypes:Creature Test\nPT:2/2\n"
                "A:AB$ GainLife | Cost$ 5 | LifeAmount$ 1 | PowerUp$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Powered", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PowerUpTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&what}, zone(player, to), 0, 0), Response::RespOk);
    }

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode tryActivate(Server_Card *card, int index = 0)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void finish(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    /// The generic cost `Command_PayCost` plans for @p token, as text.
    static std::string priced(Server_Player *player, const Server_Card *token)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(token->getId());
        cmd.set_preview(true);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : std::string();
    }
};

TEST_F(PowerUpTest, EachPowerUpAbilityActivatesOncePerObjectNotPerTurn)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powered"));
    ASSERT_EQ(tryActivate(card), Response::RespOk);
    finish(stackTop());
    EXPECT_NE(tryActivate(card), Response::RespOk);
    card->resetOnEnterBattlefield(); // a new turn (clears the per-turn counts only)
    EXPECT_NE(tryActivate(card), Response::RespOk);
}

TEST_F(PowerUpTest, ANewObjectMayActivateAgain)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powered"));
    ASSERT_EQ(tryActivate(card), Response::RespOk);
    finish(stackTop());
    move(players[0], card, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_EQ(tryActivate(put(players[0], QStringLiteral("Test Powered"))), Response::RespOk);
}

TEST_F(PowerUpTest, TakingTheAbilityBackGivesTheUseBack)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powered"));
    ASSERT_EQ(tryActivate(card), Response::RespOk);
    move(players[0], stackTop(), ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(tryActivate(card), Response::RespOk);
}

TEST_F(PowerUpTest, CostIsReducedByItsOwnManaCostWhileSummoningSick)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powered"));
    ASSERT_TRUE(card->getSummoningSick());
    ASSERT_EQ(tryActivate(card), Response::RespOk);
    EXPECT_EQ(priced(players[0], stackTop()), "3"); // {5} less the card's own {2}
}

TEST_F(PowerUpTest, CostIsNotReducedOnceItIsNoLongerSummoningSick)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powered"));
    card->setSummoningSick(false);
    ASSERT_EQ(tryActivate(card), Response::RespOk);
    EXPECT_EQ(priced(players[0], stackTop()), "5");
}

} // namespace
