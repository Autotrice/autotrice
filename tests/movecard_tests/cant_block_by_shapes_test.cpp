/** @file cant_block_by_shapes_test.cpp
 *  @brief CantBlockBy blocker properties, board-count X and ValidAttackerRelative$. Scripts are made-up cards in Forge
 * syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:1\nTypes:Creature Giant\nPT:4/4\n"},
    {"kraken", "Name:Test Kraken\nManaCost:1\nTypes:Creature Kraken\nPT:6/6\n"},
    {"island", "Name:Island\nManaCost:1\nTypes:Basic Land Island\n"},
    {"forest", "Name:Forest\nManaCost:1\nTypes:Basic Land Forest\n"},
    {"admiral", "Name:Test Admiral\nManaCost:1\nTypes:Creature Human\nPT:3/3\nS:Mode$ CantBlockBy | ValidAttacker$ "
                "Card.Self | ValidBlocker$ Creature.ControlledBy Player.isMonarch\n"},
    {"pilot", "Name:Test Pilot Aura\nManaCost:1\nTypes:Enchantment Aura\nS:Mode$ CantBlockBy | ValidAttacker$ "
              "Creature.EnchantedBy | ValidBlocker$ Creature.!ControlledBy EnchantedOwner\n"},
    {"gadabout", "Name:Test Gadabout\nManaCost:1\nTypes:Creature Human\nPT:3/3\nS:Mode$ CantBlockBy | ValidAttacker$ "
                 "Creature.Self | ValidBlocker$ Creature.noName\n"},
    {"serpent",
     "Name:Test Deep Serpent\nManaCost:1\nTypes:Creature Serpent\nPT:4/4\nS:Mode$ CantBlockBy | ValidAttacker$ "
     "Creature.Kraken+YouCtrl,Creature.Serpent+YouCtrl | ValidBlocker$ Creature.nonKraken+nonSerpent\n"},
    {"tide", "Name:Test Tide Beast\nManaCost:1\nTypes:Creature Beast\nPT:5/5\nS:Mode$ CantBlockBy | ValidAttacker$ "
             "Creature.Self | ValidBlocker$ Creature.powerLEX\nSVar:X:Count$Valid Island.YouCtrl\n"},
    {"claw", "Name:Test Claw\nManaCost:1\nTypes:Enchantment Aura\nS:Mode$ CantBlockBy | ValidAttackerRelative$ "
             "Creature.powerGEClawX | ValidBlocker$ Creature.EnchantedBy\nSVar:ClawX:Count$CardToughness\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Giant", "Test Kraken", "Test Admiral", "Test Pilot Aura", "Test Gadabout",
                             "Test Deep Serpent", "Test Tide Beast", "Test Claw"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Island", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CantBlockByShapeTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commanderRules = false)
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
                          .commanderRules = commanderRules,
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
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

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }
};

} // namespace

TEST_F(CantBlockByShapeTest, MonarchsCreaturesCantBlock)
{
    startGame();
    Server_Card *admiral = put(players[0], "Test Admiral");
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(admiral, 0, 1, {{1, bear}})}).isEmpty());
    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, 1, ges);
    const auto result = issues({attack(admiral, 0, 1, {{1, bear}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CantBlockByShapeTest, OnlyTheEnchantedOwnersCreaturesCanBlock)
{
    startGame();
    Server_Card *enchanted = put(players[0], "Test Bear");
    Server_Card *aura = put(players[2], "Test Pilot Aura");
    Server_Card *mine = put(players[0], "Test Giant");
    Server_Card *theirs = put(players[1], "Test Bear");
    aura->setParentCard(enchanted);
    const auto result = issues({attack(enchanted, 0, 1, {{1, theirs}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, theirs->getId());
    EXPECT_TRUE(issues({attack(enchanted, 0, 1, {{0, mine}})}).isEmpty());
}

TEST_F(CantBlockByShapeTest, NamelessCreaturesCantBlock)
{
    startGame();
    Server_Card *gadabout = put(players[0], "Test Gadabout");
    Server_Card *named = put(players[1], "Test Bear");
    Server_Card *nameless = put(players[1], "Test Giant");
    nameless->setFaceDown(true);
    const auto result = issues({attack(gadabout, 0, 1, {{1, named}, {1, nameless}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, nameless->getId());
}

TEST_F(CantBlockByShapeTest, SeaMonsterSubtypesOnlyBlockedByTheirKind)
{
    startGame();
    Server_Card *serpent = put(players[0], "Test Deep Serpent");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *kraken = put(players[1], "Test Kraken");
    const auto result = issues({attack(serpent, 0, 1, {{1, bear}, {1, kraken}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CantBlockByShapeTest, XCountsTheControllersIslands)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Tide Beast");
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setPT("2/2");
    put(players[0], "Island");
    EXPECT_TRUE(issues({attack(beast, 0, 1, {{1, bear}})}).isEmpty());
    put(players[0], "Island");
    EXPECT_EQ(issues({attack(beast, 0, 1, {{1, bear}})}).size(), 1);
}

TEST_F(CantBlockByShapeTest, AttackerPowerIsComparedWithTheBlockersToughness)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *small = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *aura = put(players[1], "Test Claw");
    giant->setPT("4/4");
    small->setPT("1/1");
    blocker->setPT("2/2");
    aura->setParentCard(blocker);
    EXPECT_EQ(issues({attack(giant, 0, 1, {{1, blocker}})}).size(), 1);
    EXPECT_TRUE(issues({attack(small, 0, 1, {{1, blocker}})}).isEmpty());
}

TEST_F(CantBlockByShapeTest, AutomationOffIsSilent)
{
    startGame(false);
    Server_Card *gadabout = put(players[0], "Test Gadabout");
    Server_Card *nameless = put(players[1], "Test Giant");
    nameless->setFaceDown(true);
    EXPECT_TRUE(issues({attack(gadabout, 0, 1, {{1, nameless}})}).isEmpty());
}
