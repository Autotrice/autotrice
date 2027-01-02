/** @file static_condition_match_test.cpp
 *  @brief serverrules::staticConditionMatch: the one tri-state evaluator of a static condition. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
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
    {"sigil", "Name:Test Sigil\nManaCost:1\nTypes:Artifact\n"},
    {"plain", "Name:Test Plain\nManaCost:0\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
              "AddKeyword$ Flying\n"},
    {"present", "Name:Test Present\nManaCost:0\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | IsPresent$ Artifact.YouCtrl | "
                "PresentCompare$ GE1\n"},
    {"missing",
     "Name:Test Missing\nManaCost:0\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | CheckSVar$ Nope | SVarCompare$ GE1\n"},
    {"unreadable",
     "Name:Test Unreadable\nManaCost:0\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | CheckSVar$ X | SVarCompare$ GE1\n"
     "SVar:X:Count$NotARealCountForm\n"},
    {"myturn",
     "Name:Test My Turn\nManaCost:0\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | CheckSVar$ X | SVarCompare$ GE1\n"
     "SVar:X:PlayerCountPropertyYou$HasPropertyActive\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Sigil", "Test Plain", "Test Present", "Test Missing", "Test Unreadable", "Test My Turn"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class StaticConditionMatchTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    rules::Match matchOf(const char *script, Server_Player *controller)
    {
        Server_Card *card = put(controller, script);
        const rules::CardFace *face = serverrules::faceOf(server.library, card);
        EXPECT_NE(face, nullptr);
        if (!face || face->statics.isEmpty()) {
            ADD_FAILURE() << "no static";
            return rules::Match::Unknown;
        }
        const rules::StaticCondition condition = rules::StaticCondition::parseParams(face->statics.first());
        return serverrules::staticConditionMatch(game, server.library, serverrules::livePlayers(game), condition, *face,
                                                 controller, card);
    }
};

TEST_F(StaticConditionMatchTest, NoConditionIsYes)
{
    startGame();
    EXPECT_EQ(matchOf("Test Plain", players[0]), rules::Match::Yes);
}

TEST_F(StaticConditionMatchTest, PresenceGivesYesAndNo)
{
    startGame();
    EXPECT_EQ(matchOf("Test Present", players[0]), rules::Match::No);
    put(players[0], "Test Sigil");
    EXPECT_EQ(matchOf("Test Present", players[0]), rules::Match::Yes);
}

TEST_F(StaticConditionMatchTest, UnmeasurableSVarIsUnknown)
{
    startGame();
    EXPECT_EQ(matchOf("Test Missing", players[0]), rules::Match::Unknown);
    EXPECT_EQ(matchOf("Test Unreadable", players[0]), rules::Match::Unknown);
}

// A mana ability's condition used to leave the turn unset, so a "your turn" count was Unknown there; the one
// evaluator fills it for everyone (CR 500.1: the active player is the player whose turn it is).
TEST_F(StaticConditionMatchTest, YourTurnIsFilled)
{
    startGame();
    const int active = game->turn().getActivePlayer();
    Server_Player *activePlayer = nullptr;
    Server_Player *other = nullptr;
    for (Server_Player *p : players) {
        (p->getPlayerId() == active ? activePlayer : other) = p;
    }
    ASSERT_NE(activePlayer, nullptr);
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(matchOf("Test My Turn", activePlayer), rules::Match::Yes);
    EXPECT_EQ(matchOf("Test My Turn", other), rules::Match::No);
}

} // namespace
