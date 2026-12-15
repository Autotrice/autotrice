/** @file combat_static_forms_test.cpp
 *  @brief Combat statics: remaining CantAttack, CantBlock, MustAttack and attack-restriction forms.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
    {"brute", "Name:Test Brute\nManaCost:4\nTypes:Creature Brute\nPT:4/4\n"},
    {"hawk", "Name:Test Hawk\nManaCost:2\nTypes:Creature Bird\nPT:2/2\nK:Flying\n"},
    {"edict", "Name:Test Edict\nManaCost:3\nTypes:Artifact\n"
              "S:Mode$ CantAttack | ValidCard$ Creature.powerGE3 | Target$ You | Description$ x\n"},
    {"skyward", "Name:Test Skyward\nManaCost:3\nTypes:Artifact\n"
                "S:Mode$ CantAttack | ValidCard$ Creature.withFlying | Description$ x\n"},
    {"dread", "Name:Test Dread\nManaCost:3\nTypes:Artifact\n"
              "S:Mode$ CantBlock | ValidCard$ Creature.powerLE2 | Description$ x\n"},
    {"hellbent", "Name:Test Hellbent\nManaCost:3\nTypes:Artifact\n"
                 "S:Mode$ CantAttack | ValidCard$ Creature | Condition$ Hellbent | Description$ x\n"},
    {"fury", "Name:Test Fury\nManaCost:3\nTypes:Creature Fury\nPT:3/3\n"
             "S:Mode$ MustAttack | ValidCreature$ Creature.Self | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Brute", "Test Hawk", "Test Edict", "Test Skyward", "Test Dread", "Test Hellbent", "Test Fury"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 23; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatStaticFormsTest : public ::testing::Test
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
};

// A power condition in the attacker selector bars only the big creature, and only against the static's controller.
TEST_F(CombatStaticFormsTest, PowerSelectorBarsOnlyTheBigAttackerAgainstTheController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *brute = put(players[0], "Test Brute");
    put(players[1], "Test Edict");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    const auto bad = issues({attack(brute, 0, 1)});
    ASSERT_EQ(bad.size(), 1);
    EXPECT_TRUE(bad[0].reason.contains("Test Brute can't attack because of Test Edict"));
    EXPECT_TRUE(issues({attack(brute, 0, 2)}).isEmpty()); // Target$ You: another player is fine
}

// A keyword condition in the selector.
TEST_F(CombatStaticFormsTest, KeywordSelectorBarsFliers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *hawk = put(players[0], "Test Hawk");
    put(players[1], "Test Skyward");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    ASSERT_EQ(issues({attack(hawk, 0, 1)}).size(), 1);
}

// CantBlock with a power condition names the small blocker only.
TEST_F(CombatStaticFormsTest, CantBlockPowerSelectorNamesTheSmallBlocker)
{
    startGame();
    Server_Card *brute = put(players[0], "Test Brute");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *big = put(players[1], "Test Fury");
    put(players[2], "Test Dread");
    const auto result = issues({attack(brute, 0, 1, {{1, bear}, {1, big}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("Test Bear can't block because of Test Dread"));
}

// A Condition$ gate that is false applies nothing; a true one applies the restriction.
TEST_F(CombatStaticFormsTest, ConditionGateDecidesWhetherTheRestrictionApplies)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Hellbent");
    // The opening hand is whatever startGame dealt: discard all of it so the Hellbent gate holds.
    while (!zone(players[1], ZoneNames::HAND)->getCards().isEmpty()) {
        Server_Card *held = zone(players[1], ZoneNames::HAND)->getCards().first();
        CardToMove move;
        move.set_card_id(held->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::HAND), {&move},
                                       zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    put(players[1], "Test Bear", ZoneNames::HAND); // a card in hand: the gate is false
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

// MustAttack: the creature that stayed home is named when another creature attacks.
TEST_F(CombatStaticFormsTest, MustAttackNamesTheCreatureThatStayedHome)
{
    startGame();
    Server_Card *fury = put(players[0], "Test Fury");
    Server_Card *bear = put(players[0], "Test Bear");
    fury->setTapped(false);
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("Test Fury must attack if able because of Test Fury"));
    EXPECT_TRUE(issues({attack(fury, 0, 1)}).isEmpty());
}

} // namespace
