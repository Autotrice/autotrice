/** @file blessing_gates_server_test.cpp
 *  @brief Server integration tests for Slice 2 City's Blessing gates:
 *         `T:... | Blessing$ True`, `A:AB$ ... | Activation$ Blessing`, and `DB$ ... | Condition$ Blessing`
 *         (including ascending mid-chain after Token creation and full Command_UndoResolve).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"prophet", "Name:Test Blessing Prophet\nManaCost:2 B B\nTypes:Creature Vampire\nPT:2/4\nK:Ascend\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw | "
                "Blessing$ True\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"harpy", "Name:Test Blessing Harpy\nManaCost:2 B\nTypes:Creature Harpy\nPT:2/2\nK:Ascend\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
              "Destination$ Graveyard | TriggerZones$ Battlefield | Execute$ TrigDraw | Blessing$ True\n"
              "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"arch", "Name:Test Blessing Arch\nTypes:Land\nK:Ascend\n"
             "A:AB$ Draw | Cost$ 5 T | NumCards$ 1 | Activation$ Blessing\n"},
    {"gated_draw", "Name:Test Conditional Draw\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Condition$ Blessing\n"},
    {"pride_like", "Name:Test Ascend Token Draw\nManaCost:1 W\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_cat | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Condition$ Blessing\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Blessing Prophet", "Test Blessing Harpy", "Test Blessing Arch",
                             "Test Conditional Draw", "Test Conditional Draw", "Test Ascend Token Draw"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BlessingGatesServerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("w_1_1_cat",
                                      "Name:Cat Token\nManaCost:no cost\nColors:white\n"
                                      "Types:Creature Cat\nPT:1/1\nOracle:\n");
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                game->offerTriggers(ges);
                game->recomputeStatics(ges);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void moveToGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::TABLE), {&move},
                                   player->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->offerTriggers(ges);
        game->recomputeStatics(ges);
    }

    static int count(Server_Player *player, const char *zone)
    {
        return static_cast<int>(player->getZones().value(zone)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode setBlessing(Server_Player *actor, int targetId, bool clear = false)
    {
        Command_SetDesignation cmd;
        cmd.set_designation(Command_SetDesignation::CITYS_BLESSING);
        cmd.set_player_id(targetId);
        cmd.set_clear(clear);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return actor->cmdSetDesignation(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, int abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(abilityIndex);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(BlessingGatesServerTest, TriggerBlessingTrueOffersOnlyWithBlessingAndRechecksOnResolve)
{
    startGame();
    put(players[0], "Test Blessing Harpy", ZoneNames::TABLE);
    Server_Card *bear1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::TABLE);

    // Without city's blessing: dying creature does NOT offer the Blessing$ True trigger.
    moveToGrave(players[0], bear1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);

    // Grant city's blessing -> dying creature DOES offer the trigger.
    ASSERT_EQ(setBlessing(players[0], 0), Response::RespOk);
    moveToGrave(players[0], bear2);
    ASSERT_EQ(count(players[0], ZoneNames::STACK), 1);

    // Intervening-if recheck on resolve: if city's blessing is cleared before resolving, trigger does nothing.
    ASSERT_EQ(setBlessing(players[0], 0, true), Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND);
    Server_Card *offer = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);

    // Re-grant and verify Phase$ Upkeep | Blessing$ True offers on upkeep and draws when resolved.
    put(players[0], "Test Blessing Prophet", ZoneNames::TABLE);
    ASSERT_EQ(setBlessing(players[0], 0), Response::RespOk);
    game->setActivePlayer(0);
    game->setActivePhase(1); // Upkeep
    ASSERT_EQ(count(players[0], ZoneNames::STACK), 1);
    Server_Card *upkeepOffer = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], upkeepOffer), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
}

TEST_F(BlessingGatesServerTest, ActivationBlessingRefusedWithoutBlessingAndSucceedsWithIt)
{
    startGame();
    Server_Card *arch = put(players[0], "Test Blessing Arch", ZoneNames::TABLE);
    ASSERT_NE(arch, nullptr);

    EXPECT_EQ(activate(players[0], arch, 0), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);

    ASSERT_EQ(setBlessing(players[0], 0), Response::RespOk);
    ASSERT_EQ(activate(players[0], arch, 0), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::STACK), 1);

    const int handBefore = count(players[0], ZoneNames::HAND);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
}

TEST_F(BlessingGatesServerTest, SubAbilityConditionBlessingRespectsStateAndMidChainAscend)
{
    startGame();
    const int lifeStart = life(players[0]);
    const int handStart = count(players[0], ZoneNames::HAND);

    // Without city's blessing: life gain runs, DB$ Draw | Condition$ Blessing is skipped.
    Server_Card *spell1 = put(players[0], "Test Conditional Draw", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell1), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeStart + 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handStart);

    // With 8 bears + 1 Ascend permanent (9 permanents), resolving Token -> DBDraw | Condition$ Blessing
    // pushes permanents to 10, so DBDraw runs AND Ascend grants blessing, and undo reverts all three!
    for (int i = 0; i < 8; ++i) {
        put(players[0], "Test Bear", ZoneNames::TABLE);
    }
    put(players[0], "Test Blessing Prophet", ZoneNames::TABLE);
    EXPECT_FALSE(game->hasCitysBlessing(0));

    Server_Card *prideSpell = put(players[0], "Test Ascend Token Draw", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], prideSpell), Response::RespOk);
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 10);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handStart + 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 9);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handStart);
}

} // namespace
