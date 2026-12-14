/** @file soulbond_banding_test.cpp
 *  @brief W20-8 + W23-10: Soulbond and banding combat leftovers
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"banded", "Name:Test Banded\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Banded", "Test Spider"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SoulbondBandingTest : public ::testing::Test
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
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"}, {"Test Banded", "2/2"}, {"Test Spider", "1/3"}};
                            moved->setPT(pts.value(name));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

static Response::ResponseCode dealDamage(Server_Player *player)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage cmd;
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

/// Player 0 attacks player 1 with @p attacker and player 1 blocks it with @p blocker.
void SoulbondBandingTest_runBlock(Server_Game *game,
                                  Server_Player *const *players,
                                  Server_Card *attacker,
                                  Server_Card *blocker)
{
    game->setActivePhase(5);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    Command_DeclareBlocker cmd;
    cmd.set_card_id(blocker->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(attacker->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
}

TEST_F(SoulbondBandingTest, BlockedWithoutBandingDealsDamageAutomatically)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    SoulbondBandingTest_runBlock(game, players, bear, spider);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(spider->getDamage(), 2);
    EXPECT_EQ(bear->getDamage(), 1);
}

TEST_F(SoulbondBandingTest, BandingAttackerRefusesAutomaticDamage)
{
    startGame();
    Server_Card *banded = put(players[0], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    SoulbondBandingTest_runBlock(game, players, banded, spider);
    EXPECT_EQ(dealDamage(players[0]), Response::RespContextError);
    EXPECT_EQ(spider->getDamage(), 0);
    EXPECT_EQ(banded->getDamage(), 0);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
}

TEST_F(SoulbondBandingTest, BandingBlockerRefusesAutomaticDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *banded = put(players[1], "Test Banded");
    SoulbondBandingTest_runBlock(game, players, bear, banded);
    EXPECT_EQ(dealDamage(players[0]), Response::RespContextError);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(banded->getDamage(), 0);
}

} // namespace
