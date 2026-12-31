/** @file targets_none_flashback_test.cpp
 *  @brief A1: targets:none in flashback_grant.cpp: A1: targets:none in flashback_grant.cpp
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
    {"sorcery", "Name:Test Sorcery\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    // The second link reads the card the first one targeted (Defined$ Targeted), not a target of its own.
    {"chain", "Name:Test Chain\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ Pump | ValidTgts$ Sorcery.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ Flashback | "
              "SubAbility$ DBAgain\n"
              "SVar:DBAgain:DB$ Pump | Defined$ Targeted | PumpZone$ Graveyard | KW$ Flashback\n"},
    // The card is Self, which is a spell on the stack, not a card in a graveyard.
    {"selfish", "Name:Test Selfish\nManaCost:R\nTypes:Sorcery\nA:SP$ Pump | Defined$ Self | PumpZone$ Graveyard | "
                "KW$ Flashback\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0   ? "Test Bear"
                     : i % 3 == 1 ? "Test Sorcery"
                     : i % 2      ? "Test Chain"
                                  : "Test Selfish",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsNoneFlashbackTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

TEST_F(TargetsNoneFlashbackTest, DefinedTargetedGrantsFlashbackAndUndoTakesItBack)
{
    startGame();
    Server_Card *sorcery = put(players[0], "Test Sorcery", ZoneNames::GRAVE);
    Server_Card *chain = put(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_NE(sorcery, nullptr);
    ASSERT_NE(chain, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(chain->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(sorcery->getId());
    GameEventStorage aim;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, aim), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], chain, ges), Response::RespOk);
    EXPECT_EQ(game->getPlayBook().all().size(), 1); // the chained link adds nothing the first did not
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(TargetsNoneFlashbackTest, DefinedSelfOnASpellIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *selfish = put(players[0], "Test Selfish", ZoneNames::STACK);
    ASSERT_NE(selfish, nullptr);
    GameEventStorage ges;
    resolve(players[0], selfish, ges);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
    EXPECT_EQ(selfish->getZone()->getName(), QString(ZoneNames::STACK)); // a refusal leaves the spell where it was
}

} // namespace
