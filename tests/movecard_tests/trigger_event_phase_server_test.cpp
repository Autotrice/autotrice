/** @file trigger_event_phase_server_test.cpp
 *  @brief ChangesZone `Phase$` on the server: the trigger is offered only while the game is in one of those phases
 *         (a list, a `A->B` range, one named step), for entering and for dying cards, in a 3-player game. A phase the
 *         parser cannot name keeps the trigger manual. Made-up cards in Forge syntax.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"bell", "Name:Test Main Bell\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
             "TriggerZones$ Battlefield | Phase$ Main1,Main2 | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"martyr", "Name:Test Combat Martyr\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
               "Phase$ BeginCombat->EndCombat | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"late", "Name:Test Late Arrival\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
             "T:Mode$ ChangesZone | Phase$ Declare Attackers | Origin$ Any | Destination$ Battlefield | "
             "ValidCard$ Card.Self | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Main Bell", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Combat Martyr", "main");
        deck.addCard("Test Late Arrival", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerEventPhaseTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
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

    /// Moves @p card between zones the way a player's drag does, so the trigger offers are made.
    Response::ResponseCode move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void phase(int player, int number)
    {
        game->turn().setActivePlayer(player);
        game->turn().setActivePhase(number);
    }

    /// A bear enters @p player's battlefield in the current phase.
    void bearEnters(Server_Player *player)
    {
        Server_Card *bear = place(player, "Test Bear", ZoneNames::HAND);
        ASSERT_NE(bear, nullptr);
        ASSERT_EQ(move(player, bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    }
};


TEST_F(TriggerEventPhaseTest, MainPhaseListOffersInBothMainsButNotElsewhere)
{
    startGame();
    place(players[1], "Test Main Bell", ZoneNames::TABLE); // the watcher belongs to a non-active player
    phase(0, 3);
    bearEnters(players[0]);
    EXPECT_EQ(offers(players[1]).size(), 1) << "Main1: any creature entering is seen by the watcher's controller";
    phase(0, 9);
    bearEnters(players[0]);
    EXPECT_EQ(offers(players[1]).size(), 2) << "Main2";
    phase(0, 4);
    bearEnters(players[0]);
    EXPECT_EQ(offers(players[1]).size(), 2) << "not in the beginning of combat step";
    phase(0, 10);
    bearEnters(players[2]);
    EXPECT_EQ(offers(players[1]).size(), 2) << "not in the end step";
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[2]).isEmpty()) << "a third player controls no watcher";
}

TEST_F(TriggerEventPhaseTest, OfferedTriggerResolvesAndUndoes)
{
    startGame();
    place(players[1], "Test Main Bell", ZoneNames::TABLE);
    phase(0, 3);
    bearEnters(players[0]);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolve(players[1], offers(players[1]).last()), Response::RespOk);
    EXPECT_EQ(life(players[1]), 41);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(TriggerEventPhaseTest, DiesDuringCombatRangeOnly)
{
    startGame();
    for (const int step : {3, 4, 5, 7, 8, 9}) {
        Server_Card *martyr = place(players[1], "Test Combat Martyr", ZoneNames::TABLE);
        ASSERT_NE(martyr, nullptr);
        const int before = static_cast<int>(offers(players[1]).size());
        phase(0, step);
        ASSERT_EQ(move(players[1], martyr, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk) << step;
        const bool inCombat = step >= 4 && step <= 8;
        EXPECT_EQ(static_cast<int>(offers(players[1]).size()) - before, inCombat ? 1 : 0) << "phase " << step;
    }
}

TEST_F(TriggerEventPhaseTest, NamedDeclareAttackersStep)
{
    startGame();
    for (const int step : {3, 4, 5, 6}) {
        Server_Card *late = place(players[1], "Test Late Arrival", ZoneNames::HAND);
        ASSERT_NE(late, nullptr);
        const int before = static_cast<int>(offers(players[1]).size());
        phase(0, step);
        ASSERT_EQ(move(players[1], late, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk) << step;
        EXPECT_EQ(static_cast<int>(offers(players[1]).size()) - before, step == 5 ? 1 : 0) << "phase " << step;
    }
}

} // namespace
