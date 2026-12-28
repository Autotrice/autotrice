/** @file landwalkkw_test.cpp
 *  @brief Landwalk keyword forms: Landwalk keyword forms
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
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"snowwalker", "Name:Test Snowwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Land.Snow:Snow land\n"},
    {"nonbasicwalker",
     "Name:Test Nonbasicwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Land.nonBasic:Nonbasic land\n"},
    {"legendwalker",
     "Name:Test Legendwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Land.Legendary:Legendary land\n"},
    {"multiwalker", "Name:Test Multiwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Island,Swamp\n"},
    {"swampwalker", "Name:Test Swampwalker\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\nK:Swampwalk\n"},
    {"ignorenonbasic", "Name:Test Ignore Nonbasic\nManaCost:2\nTypes:Enchantment\nS:Mode$ IgnoreLandWalk | "
                       "ValidKeyword$ Landwalk:Land.nonBasic\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"snowforest", "Name:Snow-Covered Forest\nTypes:Basic Snow Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"desert", "Name:Test Desert\nTypes:Land Desert\n"},
    {"legendland", "Name:Test Legend Land\nTypes:Legendary Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Wall", "Test Snowwalker", "Test Nonbasicwalker", "Test Legendwalker",
                             "Test Multiwalker", "Test Swampwalker", "Test Ignore Nonbasic", "Forest",
                             "Snow-Covered Forest", "Swamp", "Island", "Test Desert", "Test Legend Land"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LandwalkkwTest : public ::testing::Test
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

    static Response::ResponseCode
    block(Server_Player *player, const Server_Card *card, int attackerCard, GameEventStorage &ges)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attackerCard);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    /// Attacks player 1 with @p attacker (player 0) and moves to declare blockers.
    void attackAndAdvance(Server_Card *attacker)
    {
        game->setActivePhase(5);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage declared;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, declared), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage confirmed;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, confirmed), Response::RespOk);
        game->setActivePhase(6);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Whether a wall of player 1 may block @p walker once player 1 controls @p lands.
    Response::ResponseCode
    blockWith(const char *walker, std::initializer_list<const char *> lands, bool ignoreNonbasic = false)
    {
        startGame();
        Server_Card *attacker = put(players[0], QString::fromLatin1(walker));
        Server_Card *wall = put(players[1], "Test Wall");
        for (const char *land : lands) {
            put(players[1], QString::fromLatin1(land));
        }
        if (ignoreNonbasic) {
            put(players[2], "Test Ignore Nonbasic");
        }
        attackAndAdvance(attacker);
        GameEventStorage ges;
        return block(players[1], wall, attacker->getId(), ges);
    }
};

TEST_F(LandwalkkwTest, SnowLandwalkNeedsASnowLand)
{
    EXPECT_EQ(blockWith("Test Snowwalker", {"Forest"}), Response::RespOk);
}

TEST_F(LandwalkkwTest, SnowLandwalkRefusesBlockWithSnowLand)
{
    EXPECT_EQ(blockWith("Test Snowwalker", {"Snow-Covered Forest"}), Response::RespContextError);
}

TEST_F(LandwalkkwTest, NonbasicLandwalk)
{
    EXPECT_EQ(blockWith("Test Nonbasicwalker", {"Forest", "Swamp"}), Response::RespOk);
    EXPECT_EQ(blockWith("Test Nonbasicwalker", {"Test Desert"}), Response::RespContextError);
}

TEST_F(LandwalkkwTest, IgnoreLandwalkLiftsNonbasicForm)
{
    EXPECT_EQ(blockWith("Test Nonbasicwalker", {"Test Desert"}, true), Response::RespOk);
}

TEST_F(LandwalkkwTest, LegendaryLandwalk)
{
    EXPECT_EQ(blockWith("Test Legendwalker", {"Test Desert"}), Response::RespOk);
    EXPECT_EQ(blockWith("Test Legendwalker", {"Test Legend Land"}), Response::RespContextError);
}

TEST_F(LandwalkkwTest, MultiTypeLandwalkMatchesEitherType)
{
    EXPECT_EQ(blockWith("Test Multiwalker", {"Forest"}), Response::RespOk);
    EXPECT_EQ(blockWith("Test Multiwalker", {"Island"}), Response::RespContextError);
    EXPECT_EQ(blockWith("Test Multiwalker", {"Swamp"}), Response::RespContextError);
}

TEST_F(LandwalkkwTest, BasicWalkKeywordStillWorks)
{
    EXPECT_EQ(blockWith("Test Swampwalker", {"Forest"}), Response::RespOk);
    EXPECT_EQ(blockWith("Test Swampwalker", {"Swamp"}), Response::RespContextError);
}

} // namespace
