/** @file train_t5b_api_turn_structure_test.cpp
 *  @brief T5B-API-TURN-STRUCTURE: EndOfTurn arms an end-step duty (with undo), EndCombatPhase ends the combat phase
 *         and exiles the stack, ReverseTurnOrder flips the turn order (with undo), and AddPhase inserts a beginning
 *         phase. Uses made-up card scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"eotsac",
     "Name:Test EOT Sac\nManaCost:1 B\nTypes:Instant\nA:SP$ EndOfTurn | ValidTgts$ Creature | Defined$ Targeted | "
     "AtEOT$ Sacrifice\n"},
    {"eotexi",
     "Name:Test EOT Exile\nManaCost:1 B\nTypes:Instant\nA:SP$ EndOfTurn | ValidTgts$ Creature | Defined$ Targeted | "
     "AtEOT$ Exile\n"},
    {"endcombat", "Name:Test End Combat\nManaCost:1 W\nTypes:Instant\nA:SP$ EndCombatPhase\n"},
    {"reverse", "Name:Test Reverse\nManaCost:2\nTypes:Sorcery\nA:SP$ ReverseTurnOrder\n"},
    {"addbegin", "Name:Test Add Beginning\nManaCost:1 U\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Beginning\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test EOT Sac", "Test EOT Exile", "Test End Combat", "Test Reverse",
                             "Test Add Beginning", "Test Bear"}) {
        for (int copy = 0; copy < 4; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TurnStructureTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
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
                if (cards[i]->getName() != name) {
                    continue;
                }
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
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

TEST_F(TurnStructureTest, EndOfTurnSacrificeFiresAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test EOT Sac", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardId, bear->getId());

    game->setActivePhase(10);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(TurnStructureTest, EndOfTurnExileFiresAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test EOT Exile", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);

    game->setActivePhase(10);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(TurnStructureTest, UndoOfEndOfTurnRemovesTheDuty)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test EOT Sac", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(TurnStructureTest, EndCombatPhaseLeavesCombatForThePostcombatMain)
{
    startGame();
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    Server_Player *other = players[(game->getActivePlayer() + 1) % 3];
    Server_Card *bystander = put(other, "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bystander, nullptr);
    const int exileBefore = zone(other, ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test End Combat", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 9);
    // Every other spell and ability on the stack is exiled, like ending the turn.
    EXPECT_EQ(zone(other, ZoneNames::EXILE)->getCards().size(), exileBefore + 1);
}

TEST_F(TurnStructureTest, EndCombatPhaseOutsideCombatChangesNoPhase)
{
    startGame();
    game->setActivePhase(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test End Combat", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 3);
}

TEST_F(TurnStructureTest, ReverseTurnOrderFlipsAndUndoFlipsBack)
{
    startGame();
    EXPECT_FALSE(game->isTurnOrderReversed());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Reverse", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_TRUE(game->isTurnOrderReversed());

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_FALSE(game->isTurnOrderReversed());
}

TEST_F(TurnStructureTest, AddPhaseBeginningInsertsTheWholeBeginningPhase)
{
    startGame();
    game->setActivePhase(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Add Beginning", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);

    game->setActivePhase(4); // leaving main 1: the inserted beginning phase begins at untap
    EXPECT_EQ(game->getActivePhase(), 0);
    game->setActivePhase(1);
    EXPECT_EQ(game->getActivePhase(), 1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2);
    game->setActivePhase(3); // leaving the draw step: back to where the game was headed
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

} // namespace
