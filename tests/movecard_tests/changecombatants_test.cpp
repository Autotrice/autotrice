/** @file changecombatants_test.cpp
 *  @brief ChangeCombatants: change what an attacker attacks
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"reselector", "Name:Test Reselector\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nA:AB$ ChangeCombatants | Cost$ 0 | "
                   "Defined$ Self | Attacking$ Player.OpponentOf CardController\n"},
    {"optreselector",
     "Name:Test Optional Reselector\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nA:AB$ ChangeCombatants | "
     "Cost$ 0 | Defined$ Self | Attacking$ True | Optional$ True\n"},
    {"signpost", "Name:Test Signpost\nManaCost:2 U\nTypes:Artifact\nA:AB$ ChangeCombatants | Cost$ 0 | ValidTgts$ "
                 "Creature.attacking | Attacking$ True\n"},
    {"fortress", "Name:Test Fortress\nManaCost:3\nTypes:Battle Siege\nDefense:4\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker Test\nLoyalty:3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Reselector", "main");
        deck.addCard("Test Optional Reselector", "main");
        deck.addCard("Test Signpost", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Test Fortress", "main");
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangecombatantsTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

static Response::ResponseCode aim(Server_Player *player, Server_Card *from, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(from->getZone()->getName().toStdString());
    cmd.set_start_card_id(from->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
{
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
    }
    return request;
}

TEST_F(ChangecombatantsTest, SelfReselectsAnOpponentAndUndoes)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *elf = put(players[0], "Test Reselector");
    ASSERT_NE(elf, nullptr);
    elf->setPT("2/2");
    Command_DeclareAttacker declare;
    declare.set_card_id(elf->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);

    Command_ActivateAbility activate;
    activate.set_card_id(elf->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_EQ(prompt.prompt().options_size(), 1) << "only the other opponent is offered";
    EXPECT_EQ(prompt.prompt().min(), 1u) << "a mandatory ChangeCombatants makes the controller pick";
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt.prompt().prompt_id());
    answer.add_option(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);

    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 2);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, -1);
    EXPECT_TRUE(elf->getAttacking()) << "still attacking";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 1);
    EXPECT_TRUE(elf->getAttacking());
}

// "You may reselect": an Optional$ link is asked once, as the pick itself, which may take none.
TEST_F(ChangecombatantsTest, OptionalReselectIsOnePickThatMayTakeNone)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *elf = put(players[0], "Test Optional Reselector");
    ASSERT_NE(elf, nullptr);
    Command_DeclareAttacker declare;
    declare.set_card_id(elf->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);
    Command_ActivateAbility activate;
    activate.set_card_id(elf->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_TRUE(prompt.has_prompt());
    EXPECT_EQ(prompt.prompt().options_size(), 1);
    EXPECT_EQ(prompt.prompt().min(), 0u) << "the controller can keep the defender";
}

TEST_F(ChangecombatantsTest, TargetedAttackerCanSwitchToAPlaneswalkerAndKeepsItsBlockers)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[2], "Test Walker");
    Server_Card *signpost = put(players[0], "Test Signpost");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_TRUE(bear && walker && signpost && blocker);
    bear->setPT("2/2");
    Command_DeclareAttacker declare;
    declare.set_card_id(bear->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);
    ASSERT_TRUE(game->getCombat().setBlocker(0, bear->getId(), 1, blocker->getId()));

    Command_ActivateAbility activate;
    activate.set_card_id(signpost->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(aim(players[0], ability, bear), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_EQ(prompt.prompt().options_size(), 2) << "player 2 and their planeswalker (player 1 is attacked already)";
    int walkerIndex = -1;
    for (int i = 0; i < prompt.prompt().options_size(); ++i) {
        if (prompt.prompt().options(i).card_id() == walker->getId()) {
            walkerIndex = i;
        }
    }
    ASSERT_GE(walkerIndex, 0);
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt.prompt().prompt_id());
    answer.add_option(walkerIndex);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);

    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 2);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, walker->getId());
    ASSERT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().blockers.first(), qMakePair(1, blocker->getId()));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, -1);
}

// The ability's controller (the caster) chooses the new defender, not the attacking creature's controller.
TEST_F(ChangecombatantsTest, TheCasterAnswersNotTheAttackersController)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *signpost = put(players[1], "Test Signpost");
    ASSERT_TRUE(bear && signpost);
    Command_DeclareAttacker declare;
    declare.set_card_id(bear->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);

    Command_ActivateAbility activate;
    activate.set_card_id(signpost->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[1], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(aim(players[1], ability, bear), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[1], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_TRUE(prompt.has_prompt());
    EXPECT_EQ(prompt.prompt().responder_player_id(), players[1]->getPlayerId())
        << "the activator, not the attacker's controller";
}

TEST_F(ChangecombatantsTest, OpponentOfFormOffersEveryOtherPlayerAndAPlaneswalker)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *elf = put(players[0], "Test Reselector");
    Server_Card *walker = put(players[2], "Test Walker");
    ASSERT_TRUE(elf && walker);
    elf->setPT("2/2");
    Command_DeclareAttacker declare;
    declare.set_card_id(elf->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);

    Command_ActivateAbility activate;
    activate.set_card_id(elf->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_EQ(prompt.prompt().options_size(), 2) << "player 2 and their planeswalker";
    int walkerIndex = -1;
    int playerOptions = 0;
    for (int i = 0; i < prompt.prompt().options_size(); ++i) {
        if (prompt.prompt().options(i).card_id() == walker->getId()) {
            walkerIndex = i;
        } else if (prompt.prompt().options(i).card_id() < 0) {
            ++playerOptions;
        }
    }
    ASSERT_GE(walkerIndex, 0);
    EXPECT_EQ(playerOptions, 1) << "the other player is offered as a player option too";
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt.prompt().prompt_id());
    answer.add_option(walkerIndex);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 2);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, walker->getId());
}

TEST_F(ChangecombatantsTest, ABattleIsNotOffered)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *elf = put(players[0], "Test Reselector");
    Server_Card *fortress = put(players[2], "Test Fortress");
    ASSERT_TRUE(elf && fortress);
    elf->setPT("2/2");
    Command_DeclareAttacker declare;
    declare.set_card_id(elf->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declared), Response::RespOk);
    Command_ActivateAbility activate;
    activate.set_card_id(elf->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], ability, asked), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(asked);
    ASSERT_EQ(prompt.prompt().options_size(), 1) << "only player 2; the battle is not a candidate";
    EXPECT_LT(prompt.prompt().options(0).card_id(), 0);
}

TEST_F(ChangecombatantsTest, NotAttackingChangesNothing)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Reselector");
    ASSERT_NE(elf, nullptr);
    ResponseContainer rc(0);
    Command_ActivateAbility activate;
    activate.set_card_id(elf->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty());
}

} // namespace
