/** @file t8_841_static_cant_and_must_modes_test.cpp
 *  @brief Hazoret, Godseeker: the max-speed gate on a combined CantAttack,CantBlock static.
 *         Hazoret's script is written out here as a made-up copy.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"hazoret", "Name:Hazoret, Godseeker\nManaCost:2 R\nTypes:Legendary Creature God\nPT:5/3\nK:Indestructible\n"
                "S:Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ PlayerCountPropertyYou$"
                "HasPropertyMaxSpeed | SVarCompare$ NE1 | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Hazoret, Godseeker", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HazoretMaxSpeedTest : public ::testing::Test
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {{"Test Thorn", "2/2"},
                                                                       {"Test Spider", "1/3"},
                                                                       {"Test Gated Thorn", "2/2"},
                                                                       {"Test Bear", "2/2"},
                                                                       {"Hazoret, Godseeker", "5/3"}};
                            if (pts.contains(name)) {
                                moved->setPT(pts.value(name));
                            }
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks)
    {
        return combatRestrictionIssues(game, server.library, attacks, false);
    }

    void setSpeed(int player, int value)
    {
        GameEventStorage ges;
        players[player]->setSpeed(value, ges);
    }
};

} // namespace

// Hazoret, Godseeker can't attack or block unless its controller has max speed (speed 4).
TEST_F(HazoretMaxSpeedTest, CantAttackBelowMaxSpeedAndMayAtMaxSpeed)
{
    startGame();
    Server_Card *hazoret = put(players[0], "Hazoret, Godseeker");
    for (int speed = 0; speed <= 3; ++speed) {
        setSpeed(0, speed);
        const auto bad = issues({attack(hazoret, 0, 1)});
        ASSERT_EQ(bad.size(), 1) << "speed " << speed;
        EXPECT_TRUE(bad[0].reason.contains("Hazoret, Godseeker can't attack because of Hazoret, Godseeker"));
    }
    setSpeed(0, 4);
    EXPECT_TRUE(issues({attack(hazoret, 0, 1)}).isEmpty());
}

TEST_F(HazoretMaxSpeedTest, CantBlockBelowMaxSpeedAndMayAtMaxSpeed)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *hazoret = put(players[1], "Hazoret, Godseeker");
    const CombatAttack atk = attack(bear, 0, 1);
    for (int speed = 0; speed <= 3; ++speed) {
        setSpeed(1, speed);
        EXPECT_EQ(blockVerdict(game, server.library, atk, bear, hazoret).kind, BlockVerdict::Illegal)
            << "speed " << speed;
    }
    setSpeed(1, 4);
    EXPECT_EQ(blockVerdict(game, server.library, atk, bear, hazoret).kind, BlockVerdict::Legal);
}

// "You" is the controller: another player's max speed does not lift the restriction, and it follows who controls it.
TEST_F(HazoretMaxSpeedTest, GateReadsTheControllersSpeedOnly)
{
    startGame();
    Server_Card *mine = put(players[0], "Hazoret, Godseeker");
    Server_Card *theirs = put(players[1], "Hazoret, Godseeker");
    setSpeed(0, 4);
    setSpeed(1, 0);
    EXPECT_TRUE(issues({attack(mine, 0, 2)}).isEmpty());
    EXPECT_EQ(issues({attack(theirs, 1, 2)}).size(), 1);
    setSpeed(0, 0);
    setSpeed(1, 4);
    EXPECT_EQ(issues({attack(mine, 0, 2)}).size(), 1);
    EXPECT_TRUE(issues({attack(theirs, 1, 2)}).isEmpty());
}
