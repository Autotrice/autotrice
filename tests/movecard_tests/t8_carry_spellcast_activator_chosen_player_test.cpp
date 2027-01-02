/** @file t8_carry_spellcast_activator_chosen_player_test.cpp
 *  @brief SpellCast with ValidActivatingPlayer$ Player.Chosen (the player the watcher chose as it entered), and
 *         Defined$ TriggeredActivator in Mill. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
    {"curse", "Name:Test Curse\nManaCost:2\nTypes:Creature Horror\nPT:1/1\n"
              "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Chosen | Execute$ TrigMill | "
              "TriggerZones$ Battlefield | TriggerDescription$ Whenever the chosen player casts a spell, they mill.\n"
              "SVar:TrigMill:DB$ Mill | Defined$ TriggeredActivator | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 2 ? "Test Curse" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenActivatorTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }
};

Server_Card *offeredTrigger(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

Server_Card *castFromHand(Server_Player *me, Server_Card *card)
{
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(me->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(me->getPlayerId());
    move->set_target_zone(ZoneNames::STACK);
    move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(me->processGameCommand(command, rc, ges), Response::RespOk);
    return card;
}

Response::ResponseCode payFor(Server_Player *me, Server_Card *card, std::string *issue = nullptr)
{
    Command_PayCost cmd;
    cmd.set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = me->cmdPayCost(cmd, rc, ges);
    if (issue) {
        if (const auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            if (re->issues_size() > 0) {
                *issue = re->issues(0);
            }
        }
    }
    return code;
}

void setPool(Server_Player *me, const QString &name, int value)
{
    for (Server_Counter *c : me->getCounters()) {
        if (c->getName() == name) {
            c->setCount(value);
            return;
        }
    }
    ADD_FAILURE() << "no counter " << name.toStdString();
}

int graveyardSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::GRAVE)->getCards().size();
}

TEST_F(ChosenActivatorTest, TheChosenPlayersCastOffersTheTriggerAndTheyMill)
{
    startGame();
    game->turn().setActivePhase(3);
    Server_Player *me = players[0];
    ASSERT_EQ(game->turn().getActivePlayer(), me->getPlayerId());
    Server_Card *curse = put(me, "Test Curse");
    ASSERT_NE(curse, nullptr);
    curse->setChosenPlayerId(me->getPlayerId());
    Server_Card *bear = put(me, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    castFromHand(me, bear);
    Server_Card *trigger = offeredTrigger(me);
    ASSERT_NE(trigger, nullptr) << "the chosen player's cast is offered the trigger";
    const int before = graveyardSize(me);
    GameEventStorage ges;
    EXPECT_EQ(resolve(me, trigger, ges), Response::RespOk);
    EXPECT_EQ(graveyardSize(me), before + 1);
    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(me, undoGes), Response::RespOk);
    EXPECT_EQ(graveyardSize(me), before);
}

TEST_F(ChosenActivatorTest, AnotherPlayersCastIsNotOffered)
{
    startGame();
    game->turn().setActivePhase(3);
    Server_Player *me = players[0];
    Server_Card *curse = put(me, "Test Curse");
    ASSERT_NE(curse, nullptr);
    curse->setChosenPlayerId(players[1]->getPlayerId());
    Server_Card *bear = put(me, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    castFromHand(me, bear);
    EXPECT_EQ(offeredTrigger(me), nullptr);
}

TEST_F(ChosenActivatorTest, NoChosenPlayerOffersNothing)
{
    startGame();
    game->turn().setActivePhase(3);
    Server_Player *me = players[0];
    ASSERT_NE(put(me, "Test Curse"), nullptr);
    Server_Card *bear = put(me, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    castFromHand(me, bear);
    EXPECT_EQ(offeredTrigger(me), nullptr);
}

} // namespace
