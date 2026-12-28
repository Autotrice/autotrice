/** @file dig_attacking_test.cpp
 *  @brief W22-13 Dig/DigUntil Attacking$: Put creatures onto battlefield attacking via combat::enterAttacking
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"dig_atk",
     "Name:Test Dig Attack\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 2 | ChangeValid$ Creature | DestinationZone$ Battlefield | Tapped$ True | Attacking$ True | "
     "SkipReorder$ True\n"},
    {"diguntil_atk",
     "Name:Test DigUntil Attack\nManaCost:2 R\nTypes:Instant\n"
     "A:SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Tapped$ True | Attacking$ True | "
     "RevealRandomOrder$ True\n"},
    {"diguntil_untapped",
     "Name:Test DigUntil Untapped\nManaCost:2 R\nTypes:Instant\n"
     "A:SP$ DigUntil | Valid$ Creature | FoundDestination$ Battlefield | Attacking$ True | RevealRandomOrder$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 18; ++i) {
        deck.addCard("Test Plains", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Dig Attack", "main");
        deck.addCard("Test DigUntil Attack", "main");
        deck.addCard("Test DigUntil Untapped", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigAttackingTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(int playerCount = 2, bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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
        keepAllOpeningHands(game);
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

    /// Places a card named @p name at the top of @p player's library and returns it.
    static Server_Card *putTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                if (i == 0) {
                    return cards[0];
                }
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return deck->getCards().value(0);
            }
        }
        return put(player, name, ZoneNames::DECK);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    void makeCombatActive(Server_Player *attacker, Server_Card *bear, int defenderId)
    {
        ASSERT_NE(bear, nullptr);
        game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        confirm.set_force(true);
        ASSERT_EQ(attacker->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    const CombatAttack *attackOf(Server_Player *controller, Server_Card *card) const
    {
        return game->getCombat().findAttack(controller->getPlayerId(), card->getId());
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }
};

TEST_F(DigAttackingTest, DigEntersTappedAndAttackingInTwoPlayerCombatAndUndoes)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear"), players[1]->getPlayerId());
    Server_Card *plains = putTop(players[0], "Test Plains");
    Server_Card *bear = putTop(players[0], "Test Bear");
    ASSERT_NE(plains, nullptr);
    ASSERT_NE(bear, nullptr);

    Server_Card *spell = put(players[0], "Test Dig Attack", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = attackOf(players[0], bear);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(attack->enteredAttacking);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(onTable(players[0], bear));
    EXPECT_EQ(attackOf(players[0], bear), nullptr);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().value(0), bear);
}

TEST_F(DigAttackingTest, DigUntilEntersTappedAndAttackingInTwoPlayerCombatAndUndoes)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear"), players[1]->getPlayerId());
    Server_Card *bear = putTop(players[0], "Test Bear");
    Server_Card *plains = putTop(players[0], "Test Plains");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(plains, nullptr);

    Server_Card *spell = put(players[0], "Test DigUntil Attack", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = attackOf(players[0], bear);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(attack->enteredAttacking);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(onTable(players[0], bear));
    EXPECT_EQ(attackOf(players[0], bear), nullptr);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().value(0), plains);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().value(1), bear);
}

TEST_F(DigAttackingTest, DigUntilWithoutTappedAttacksUntapped)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear"), players[1]->getPlayerId());
    Server_Card *bear = putTop(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);

    Server_Card *spell = put(players[0], "Test DigUntil Untapped", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(bear->getAttacking());
    EXPECT_NE(attackOf(players[0], bear), nullptr);
}

TEST_F(DigAttackingTest, ThreePlayerCombatPromptsForDefenderOnDigAndDigUntil)
{
    startGame(3);
    makeCombatActive(players[0], put(players[0], "Test Bear"), players[1]->getPlayerId());
    putTop(players[0], "Test Plains");
    Server_Card *digBear = putTop(players[0], "Test Bear");

    Server_Card *digSpell = put(players[0], "Test Dig Attack", ZoneNames::STACK);
    GameEventStorage digGes;
    ASSERT_EQ(resolve(players[0], digSpell, digGes), Response::RespOk);
    const Event_PromptRequest digReq = requestOf(digGes);
    ASSERT_EQ(digReq.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    ASSERT_EQ(digReq.prompt().options_size(), 2);
    EXPECT_FALSE(onTable(players[0], digBear));

    GameEventStorage digDone;
    ASSERT_EQ(answer(players[0], digReq.prompt().prompt_id(), 1, digDone), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], digBear));
    const CombatAttack *digAttack = attackOf(players[0], digBear);
    ASSERT_NE(digAttack, nullptr);
    EXPECT_EQ(digAttack->defenderPlayerId, players[2]->getPlayerId());

    Server_Card *untilBear = putTop(players[0], "Test Bear");
    putTop(players[0], "Test Plains");
    Server_Card *untilSpell = put(players[0], "Test DigUntil Attack", ZoneNames::STACK);
    GameEventStorage untilGes;
    ASSERT_EQ(resolve(players[0], untilSpell, untilGes), Response::RespOk);
    const Event_PromptRequest untilReq = requestOf(untilGes);
    ASSERT_EQ(untilReq.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    ASSERT_EQ(untilReq.prompt().options_size(), 2);
    EXPECT_FALSE(onTable(players[0], untilBear));

    GameEventStorage untilDone;
    ASSERT_EQ(answer(players[0], untilReq.prompt().prompt_id(), 1, untilDone), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], untilBear));
    const CombatAttack *untilAttack = attackOf(players[0], untilBear);
    ASSERT_NE(untilAttack, nullptr);
    EXPECT_EQ(untilAttack->defenderPlayerId, players[2]->getPlayerId());
}

TEST_F(DigAttackingTest, NonAttackingPlayerEntersNormallyWithoutAttacking)
{
    startGame(3);
    makeCombatActive(players[0], put(players[0], "Test Bear"), players[1]->getPlayerId());
    Server_Card *bear = putTop(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);

    Server_Card *spell = put(players[1], "Test DigUntil Attack", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    ASSERT_TRUE(onTable(players[1], bear));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_EQ(attackOf(players[1], bear), nullptr);
}

TEST_F(DigAttackingTest, OutsideCombatStaysManual)
{
    startGame(2);
    Server_Card *bear = putTop(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);

    Server_Card *digSpell = put(players[0], "Test Dig Attack", ZoneNames::STACK);
    GameEventStorage digGes;
    EXPECT_EQ(resolve(players[0], digSpell, digGes), Response::RespContextError);
    EXPECT_FALSE(onTable(players[0], bear));
    EXPECT_FALSE(game->gapRecorder().empty());

    Server_Card *untilSpell = put(players[0], "Test DigUntil Attack", ZoneNames::STACK);
    GameEventStorage untilGes;
    EXPECT_EQ(resolve(players[0], untilSpell, untilGes), Response::RespContextError);
    EXPECT_FALSE(onTable(players[0], bear));
}

TEST_F(DigAttackingTest, AutomationOffDoesNotResolve)
{
    startGame(2, false, false);
    Server_Card *spell = put(players[0], "Test DigUntil Attack", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
}

} // namespace
