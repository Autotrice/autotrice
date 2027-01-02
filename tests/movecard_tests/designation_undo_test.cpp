/** @file designation_undo_test.cpp
 *  @brief Day/night and speed changes a resolve makes are recorded once, through the same undo path as the monarch,
 *         the initiative and the city's blessing, and undo puts the state back exactly (CR 730, CR 702.179).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"cathar", "Name:Test Cathar\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\nK:Daybound\n"},
    {"racer", "Name:Test Racer\nManaCost:2 R\nTypes:Creature Human Pilot\nPT:2/2\nK:Start your engines\n"},
    {"hurt", "Name:Test Hurt\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ Opponent | LifeAmount$ 3\n"},
    {"daynight",
     "Name:Test Day Then Night\nManaCost:1 B\nTypes:Sorcery\nA:SP$ DayTime | Value$ Day | SubAbility$ DBNight\n"
     "SVar:DBNight:DB$ DayTime | Value$ Night\n"},
    {"twocrown", "Name:Test Two Crowns\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ You | "
                 "SubAbility$ DBFoe\nSVar:DBFoe:DB$ BecomeMonarch | Defined$ Opponent\n"},
    {"night", "Name:Test Night\nManaCost:1 B\nTypes:Sorcery\nA:SP$ DayTime | Value$ Night\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Cathar", "Test Racer", "Test Hurt", "Test Night", "Test Day Then Night", "Test Two Crowns"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DesignationUndoTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()}, rc);
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || QString::fromLatin1(from) == QString::fromLatin1(to)) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    /// Puts @p name on its owner's stack and resolves it.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *spell = place(player, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(resolveCmd(player, spell), Response::RespOk);
        }
        return spell;
    }
};

// A permanent that makes it day as it enters records that with its resolve: one undo takes the day away again.
TEST_F(DesignationUndoTest, DayMadeByAnEnteringPermanentIsUndoneWithTheResolve)
{
    startGame();
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    ASSERT_NE(cast(players[0], "Test Cathar"), nullptr);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

// A DayTime effect from nothing: undo leaves neither day nor night, exactly as before.
TEST_F(DesignationUndoTest, DayTimeEffectFromNeitherIsUndoneToNeither)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Night"), nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

// Undo refuses once day and night has changed since the resolve, for the enter path as for the effect.
TEST_F(DesignationUndoTest, UndoRefusedWhenTheTimeOfDayChangedSince)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Cathar"), nullptr);
    game->setDayTime(Server_Game::DayTime::Night);
    EXPECT_NE(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
}

// "Start your engines!" on a resolving permanent: undo takes the speed back to none.
TEST_F(DesignationUndoTest, SpeedStartedByAnEnteringPermanentIsUndone)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Racer"), nullptr);
    ASSERT_EQ(players[0]->getSpeed(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getSpeed(), 0);
}

// An opponent losing life in a resolve raises speed; undoing it puts life and speed back, and the turn may raise it
// again.
TEST_F(DesignationUndoTest, SpeedRaisedByLifeLossIsUndoneWithTheResolve)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Racer"), nullptr);
    ASSERT_EQ(players[0]->getSpeed(), 1);
    const int life = players[1]->getLifeTotal();
    ASSERT_NE(cast(players[0], "Test Hurt"), nullptr);
    ASSERT_EQ(players[1]->getLifeTotal(), life - 3);
    ASSERT_EQ(players[0]->getSpeed(), 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
    EXPECT_EQ(players[0]->getSpeed(), 1);
    GameEventStorage ges;
    players[1]->changeLife(-1, ges);
    EXPECT_EQ(players[0]->getSpeed(), 2);
}

// Two day/night changes in one resolve: undo takes them back in reverse and does not refuse its own second change.
TEST_F(DesignationUndoTest, TwoDayTimeChangesInOneResolveUndoToTheStart)
{
    startGame();
    ASSERT_NE(cast(players[0], "Test Day Then Night"), nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

// Two monarch changes in one resolve (you, then the opponent): undo gives the crown back to nobody.
TEST_F(DesignationUndoTest, TwoMonarchChangesInOneResolveUndoToTheStart)
{
    startGame();
    ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
    ASSERT_NE(cast(players[0], "Test Two Crowns"), nullptr);
    ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[1]->getPlayerId());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
}

} // namespace
