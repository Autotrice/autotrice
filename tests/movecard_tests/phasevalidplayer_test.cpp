/** @file phasevalidplayer_test.cpp
 *  @brief Phase trigger ValidPlayer$
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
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
    {"clock",
     "Name:Test Clock\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player.Active | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Clock", "main");
    return deck.writeToString_Native().toStdString();
}

class PhasevalidplayerTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

TEST_F(PhasevalidplayerTest, PlayerActiveOffersInEachPlayersTurn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Clock"), nullptr);
    auto offers = [&](Server_Player *player) {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    };
    auto goTo = [&](Server_Player *who, int phase) {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        GameEventStorage ges;
        ResponseContainer rc(0);
        passAsJudge(command, ges);
        return who->processGameCommand(command, rc, ges);
    };
    ASSERT_EQ(goTo(players[0], 2), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1) << "the controller's own draw step";

    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    GameEventStorage ges;
    ResponseContainer rc(0);
    passAsJudge(next, ges);
    ASSERT_EQ(players[0]->processGameCommand(next, rc, ges), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(goTo(players[1], 2), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 2) << "an opponent's draw step too";
}

} // namespace
