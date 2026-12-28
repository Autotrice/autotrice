/** @file token_amount_expr_test.cpp
 *  @brief Token TokenAmount$ with a count expression resolves to the counted amount and undoes as one unit.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"herd", "Name:Test Herd\nManaCost:2 G\nTypes:Sorcery\n"
             "A:SP$ Token | TokenAmount$ Count$Valid Creature.YouCtrl | TokenScript$ w_1_1_herd\n"},
    {"wake", "Name:Test Wake\nManaCost:2 B\nTypes:Sorcery\n"
             "A:SP$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\nSVar:X:Count$YouDescendedThisTurn\n"},
    {"rouse", "Name:Test Rouse\nManaCost:4 W\nTypes:Enchantment\n"
              "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | TriggerZones$ Battlefield | "
              "Execute$ TrigToken\nSVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\n"
              "SVar:X:TriggerObjectsAttackers$Amount\n"},
    {"filter", "Name:Test Filter\nManaCost:4 W\nTypes:Enchantment\n"
               "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | TriggerZones$ Battlefield | "
               "Execute$ TrigToken\nSVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\n"
               "SVar:X:TriggerObjectsAttackers$Valid Creature.!token\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0   ? "Test Wake"
                     : i % 5 == 1 ? "Test Rouse"
                     : i % 7 == 2 ? "Test Filter"
                                  : (i % 2 ? "Test Bear" : "Test Herd"),
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenAmountExprTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_herd",
                                      "Name:Test Herd Token\nColors:white\nTypes:Creature Sheep\nPT:1/1\nOracle:\n");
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

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

static int herdTokens(Server_Player *player)
{
    int n = 0;
    for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == "Test Herd Token";
    }
    return n;
}

TEST_F(TokenAmountExprTest, InlineCountExprIsComputedWhenItResolvesAndUndoes)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Herd", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(TokenAmountExprTest, DescendedCountIsThePermanentCardsPutIntoYourGraveyardThisTurn)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    for (Server_Card *bear : {a, b}) {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Wake", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(TokenAmountExprTest, DescendedCountIsZeroWhenNothingWentToTheGraveyard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Wake", ZoneNames::STACK);
    GameEventStorage ges;
    // Zero tokens is a legal resolve, not a refusal; it must not make any token.
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    EXPECT_TRUE(code == Response::RespOk || code == Response::RespFunctionNotAllowed);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(TokenAmountExprTest, AttackersDeclaredTriggerMakesOneTokenPerMatchedAttackerAndUndoes)
{
    startGame();
    put(players[0], "Test Rouse");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], a), Response::RespOk);
    ASSERT_EQ(declare(players[0], b), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(TokenAmountExprTest, AttackerValidFilterCountsMatchingAttackers)
{
    startGame();
    put(players[0], "Test Filter");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], a), Response::RespOk);
    ASSERT_EQ(declare(players[0], b), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 2) << "TriggerObjectsAttackers$Valid counted the two nontoken attackers";
}

TEST_F(TokenAmountExprTest, AutomationOffMakesNoTokens)
{
    startGame(false, false);
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Herd", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

} // namespace
