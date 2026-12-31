/** @file train_t8_275_card_valued_references_smaller_keys_part_1_p2_test.cpp
 *  @brief An ability reads the player its permanent chose as it entered (`Defined$ ChosenPlayer`) as it was when the
 *         ability went on the stack (CR 113.7a), and a chosen player who has since conceded makes it a no-op
 *         (CR 800.4a), not a manual-resolve refusal.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using QuietUserInterface = movecard_test::NoticeRecordingUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"rack", "Name:Test Rack\nManaCost:4\nTypes:Artifact\nK:ETBReplacement:Other:ChooseP\n"
             "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"
             "A:AB$ DealDamage | Cost$ 0 | NumDmg$ 3 | Defined$ ChosenPlayer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Rack", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenPlayerLkiTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck(), .commander = true});
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Brings the Rack to hand and puts it on the battlefield with a client's Command_MoveCard (the enters hook runs).
    Server_Card *enterRack(Server_Player *player)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_Card *inHand = nullptr;
        for (int i = 0; i < deck->getCards().size() && !inHand; ++i) {
            if (deck->getCards()[i]->getName() == QLatin1String("Test Rack")) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, player->getZones().value(ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                inHand = player->getZones().value(ZoneNames::HAND)->getCards().last();
            }
        }
        if (!inHand) {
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
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        if (pendingId() != 0) { // a single option may still be asked
            Command_PromptResponse answer;
            answer.set_prompt_id(pendingId());
            answer.add_option(0);
            GameEventStorage done;
            ResponseContainer rc2(0);
            EXPECT_EQ(players[0]->cmdPromptResponse(answer, rc2, done), Response::RespOk);
        }
        return player->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Activates the rack's damage ability and returns the stack token it put there.
    Server_Card *activate(Server_Card *rack)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(rack->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> cards = players[0]->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode resolve(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }
};

} // namespace

TEST_F(ChosenPlayerLkiTest, TheEnteringChoiceIsDamagedByTheAbility)
{
    startGame();
    Server_Card *rack = enterRack(players[0]);
    ASSERT_NE(rack, nullptr);
    ASSERT_EQ(rack->getChosenPlayerId(), players[1]->getPlayerId());
    Server_Card *token = activate(rack);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getOfferedChosenPlayerId(), players[1]->getPlayerId());
    const int before = life(players[1]);
    EXPECT_EQ(resolve(token), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3);
}

TEST_F(ChosenPlayerLkiTest, AbilityOnTheStackKeepsTheChoiceItWasPutThereWith)
{
    startGame();
    Server_Card *rack = enterRack(players[0]);
    ASSERT_NE(rack, nullptr);
    Server_Card *token = activate(rack);
    ASSERT_NE(token, nullptr);
    // The permanent forgets its choice (it left play, or came back and chose again): the ability on the stack does not.
    rack->setChosenPlayerId(-1);
    const int before = life(players[1]);
    EXPECT_EQ(resolve(token), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3);
}

TEST_F(ChosenPlayerLkiTest, ConcededChosenPlayerMakesTheAbilityANoOpNotARefusal)
{
    startGame();
    Server_Card *rack = enterRack(players[0]);
    ASSERT_NE(rack, nullptr);
    Server_Card *token = activate(rack);
    ASSERT_NE(token, nullptr);
    players[1]->setConceded(true);
    const int before = life(players[0]);
    EXPECT_EQ(resolve(token), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    // Resolved (no manual refusal left it on the stack).
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_NE(card->getId(), token->getId());
    }
}
