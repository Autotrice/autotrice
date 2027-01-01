/** @file reconfigurekw_test.cpp
 *  @brief Reconfigure keyword: Reconfigure keyword
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
    {"shifter",
     "Name:Test Shifter\nManaCost:2\nTypes:Artifact Creature Equipment Construct\nPT:2/2\nK:Reconfigure:3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Shifter", "main");
    return deck.writeToString_Native().toStdString();
}

class ReconfigurekwTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    bool isCreature(Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).types.contains(QStringLiteral("Creature"));
    }

    /// Activates ability @p index of @p source (aimed at @p host when given) and resolves it.
    Response::ResponseCode run(Server_Card *source, int index, Server_Card *host = nullptr)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = activate(players[0], source, index, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *token = stackTop(players[0]);
        if (!token) {
            return Response::RespContextError;
        }
        if (host) {
            EXPECT_EQ(arrow(players[0], token, host), Response::RespOk);
        }
        GameEventStorage resolved;
        return resolve(players[0], token, resolved);
    }
};

TEST_F(ReconfigurekwTest, AttachMakesItNotACreatureAndUndoRestoresIt)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(shifter, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(isCreature(shifter));
    ASSERT_EQ(run(shifter, 0, bear), Response::RespOk);
    EXPECT_EQ(shifter->getParentCard(), bear);
    EXPECT_TRUE(bear->getAttachedCards().contains(shifter));
    EXPECT_FALSE(isCreature(shifter));
    EXPECT_TRUE(isCreature(bear));

    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(shifter->getParentCard(), nullptr);
    EXPECT_TRUE(isCreature(shifter));
}

TEST_F(ReconfigurekwTest, UnattachMakesItACreatureAgainAndUndoReattaches)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(run(shifter, 0, bear), Response::RespOk);
    ASSERT_EQ(shifter->getParentCard(), bear);

    ASSERT_EQ(run(shifter, 1), Response::RespOk);
    EXPECT_EQ(shifter->getParentCard(), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_TRUE(isCreature(shifter));

    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(shifter->getParentCard(), bear);
    EXPECT_FALSE(isCreature(shifter));
}

TEST_F(ReconfigurekwTest, CantAttachToItself)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter");
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], shifter, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    // `Other` keeps the Shifter out of its own target list: aiming at itself is refused or does nothing.
    arrow(players[0], token, shifter);
    GameEventStorage resolved;
    resolve(players[0], token, resolved);
    EXPECT_EQ(shifter->getParentCard(), nullptr);
}

TEST_F(ReconfigurekwTest, AutomationOffLeavesItManual)
{
    startGame(false, false);
    Server_Card *shifter = put(players[0], "Test Shifter");
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    if (activate(players[0], shifter, 0, ges) == Response::RespOk) {
        Server_Card *token = stackTop(players[0]);
        ASSERT_NE(token, nullptr);
        arrow(players[0], token, bear);
        GameEventStorage resolved;
        resolve(players[0], token, resolved);
    }
    EXPECT_EQ(shifter->getParentCard(), nullptr);
    EXPECT_TRUE(isCreature(shifter));
}

} // namespace
