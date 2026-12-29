/** @file illegal_blocks_test.cpp
 *  @brief Tests for ILLEGAL-BLOCKS: declareBlocker refuses a block the server is certain is illegal (static can't
 *         block / can't be blocked by, shadow, landwalk); force still declares it and it is listed; uncertain cases only
 *         advise. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"knight", "Name:Test Knight\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\nK:Vigilance\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:4\n"},
    {"flyer", "Name:Test Flyer\nManaCost:2 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\nK:Reach\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\nK:Menace\n"},
    {"shade", "Name:Test Shade\nManaCost:2 B\nTypes:Creature Shade\nPT:1/1\nK:Shadow\n"},
    {"fog", "Name:Test Fog Bank\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantBlock | ValidCard$ Creature.Other\n"},
    {"forestwalker", "Name:Test Forestwalker\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Forest\n"},
    {"ignoreforest", "Name:Test Ignore Forest\nManaCost:2\nTypes:Enchantment\nS:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Forest\n"},
    {"oppveil", "Name:Test Opp Veil\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ Creature.YouCtrl | "
                "ValidBlocker$ Creature.OppCtrl\n"},
    {"veil", "Name:Test Veil\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ Creature.YouCtrl | "
             "ValidBlocker$ Creature.Wall\n"},
    {"mist", "Name:Test Mist\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantBlock | ValidCard$ Creature.Other | "
             "Condition$ TestNeverSupported\n"},
    {"lurewall", "Name:Test Lure Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nS:Mode$ MustBlock | ValidCreature$ "
                 "Card.Self | Description$ CARDNAME blocks each combat if able.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Wall", "Test Wall", "Test Flyer", "Test Spider",
                             "Test Ogre", "Test Shade", "Test Shade", "Test Fog Bank", "Test Forestwalker",
                             "Test Ignore Forest", "Test Veil", "Test Opp Veil", "Test Mist", "Test Lure Wall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QList<Event_CombatChanged> combatEventsOf(const GameEventStorage &ges)
{
    QList<Event_CombatChanged> result;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_CombatChanged::ext)) {
            result.append(item->getGameEvent().GetExtension(Event_CombatChanged::ext));
        }
    }
    return result;
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;
constexpr int kMain1 = 3;
constexpr int kMain2 = 9;

class CombatTest : public ::testing::Test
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

    void startGame(bool automate = true)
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

    static Response::ResponseCode declare(Server_Player *player,
                                          const Server_Card *card,
                                          int defenderPlayer,
                                          GameEventStorage &ges,
                                          int defenderCard = -1,
                                          bool force = false,
                                          bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(defenderCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode
    block(Server_Player *player, const Server_Card *card, int attackerPlayer, int attackerCard, GameEventStorage &ges,
          bool force = false, bool remove = false)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    static Response::ResponseCode
    confirmBlocks(Server_Player *player, GameEventStorage &ges, bool unconfirm = false, bool force = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        cmd.set_force(force);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Declares @p attacker (player 0) at player 1, confirms the attackers and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Declares @p card against player 1 and expects it to work.
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameEventStorage ges;
        ASSERT_EQ(declare(players[0], card, defender, ges, defenderCard), Response::RespOk);
    }

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }
};

} // namespace

namespace
{
QString refusalOf(const GameEventStorage &ges)
{
    const auto notices = noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED);
    return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
}

bool anyIssueContains(const QList<CombatIssue> &issues, const QString &text)
{
    for (const CombatIssue &issue : issues) {
        if (issue.reason.contains(text)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(CombatTest, StaticCantBlockIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[2], "Test Fog Bank");
    attackAndAdvance({bear});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], blocker, 0, bear->getId(), ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Fog Bank")) << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getCombat().findAttack(0, bear->getId())->blockers.isEmpty());
}

TEST_F(CombatTest, CantBeBlockedByMatchingCreaturesIsRefusedAndOthersAreNot)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Veil");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *other = put(players[1], "Test Bear");
    attackAndAdvance({bear});
    GameEventStorage refused;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), refused), Response::RespContextError);
    EXPECT_TRUE(refusalOf(refused).contains("Test Veil")) << refusalOf(refused).toStdString();
    GameEventStorage accepted;
    EXPECT_EQ(block(players[1], other, 0, bear->getId(), accepted), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
}

TEST_F(CombatTest, ShadowBothWays)
{
    startGame();
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirShade = put(players[1], "Test Shade");
    Server_Card *theirBear = put(players[1], "Test Bear");
    attackAndAdvance({shade, bear});
    GameEventStorage g1, g2, g3, g4;
    EXPECT_EQ(block(players[1], theirBear, 0, shade->getId(), g1), Response::RespContextError);
    EXPECT_EQ(block(players[1], theirShade, 0, bear->getId(), g2), Response::RespContextError);
    EXPECT_EQ(block(players[1], theirShade, 0, shade->getId(), g3), Response::RespOk);
    EXPECT_EQ(block(players[1], theirBear, 0, bear->getId(), g4), Response::RespOk);
}

TEST_F(CombatTest, LandwalkNeedsTheLandAndIgnoreLandwalkLifts)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Forestwalker");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({walker});
    GameEventStorage open;
    EXPECT_EQ(block(players[1], wall, 0, walker->getId(), open), Response::RespOk);
    GameEventStorage removed;
    ASSERT_EQ(block(players[1], wall, 0, walker->getId(), removed, false, true), Response::RespOk);
    put(players[1], "Forest");
    GameEventStorage refused;
    EXPECT_EQ(block(players[1], wall, 0, walker->getId(), refused), Response::RespContextError);
    put(players[2], "Test Ignore Forest");
    GameEventStorage lifted;
    EXPECT_EQ(block(players[1], wall, 0, walker->getId(), lifted), Response::RespOk);
}

TEST_F(CombatTest, ForceDeclaresEveryRefusedBlockAndItIsListed)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    put(players[2], "Test Fog Bank");
    attackAndAdvance({bear, shade});
    GameEventStorage g1, g2;
    EXPECT_EQ(block(players[1], blocker, 0, bear->getId(), g1, true), Response::RespOk);
    EXPECT_EQ(block(players[1], other, 0, shade->getId(), g2, true), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
    EXPECT_EQ(game->getCombat().findAttack(0, shade->getId())->blockers.size(), 1);
    const auto &issues = game->getCombat().getIssues();
    EXPECT_TRUE(anyIssueContains(issues, "because of Test Fog Bank"));
    EXPECT_TRUE(anyIssueContains(issues, "Shadow"));
}

TEST_F(CombatTest, UncertainConditionOnlyAdvises)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[2], "Test Mist");
    attackAndAdvance({bear});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], blocker, 0, bear->getId(), ges), Response::RespOk);
    EXPECT_TRUE(anyIssueContains(game->getCombat().getIssues(), "Test Mist"));
}

TEST_F(CombatTest, MenaceIsJudgedAtConfirmNotPerBlock)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *one = put(players[1], "Test Bear");
    Server_Card *two = put(players[1], "Test Bear");
    attackAndAdvance({ogre});
    GameEventStorage g1;
    EXPECT_EQ(block(players[1], one, 0, ogre->getId(), g1), Response::RespOk);
    GameEventStorage early;
    EXPECT_EQ(confirmBlocks(players[1], early), Response::RespContextError);
    GameEventStorage g2;
    EXPECT_EQ(block(players[1], two, 0, ogre->getId(), g2), Response::RespOk);
    GameEventStorage ok;
    EXPECT_EQ(confirmBlocks(players[1], ok), Response::RespOk);
}

TEST_F(CombatTest, RefusalKeepsTheEarlierBlock)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear, shade});
    GameEventStorage g1, g2;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), g1), Response::RespOk);
    EXPECT_EQ(block(players[1], wall, 0, shade->getId(), g2), Response::RespContextError);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
    EXPECT_TRUE(game->getCombat().findAttack(0, shade->getId())->blockers.isEmpty());
}

TEST_F(CombatTest, MustBlockIsNotReportedForACreatureThatCannotBlock)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Lure Wall");
    attackAndAdvance({bear});
    const auto attacks = game->getCombat().getAttacks();
    EXPECT_TRUE(anyIssueContains(combatRestrictionIssues(game, server.library, attacks, false), "must block"));
    put(players[0], "Test Veil"); // can't be blocked by Walls
    EXPECT_FALSE(anyIssueContains(combatRestrictionIssues(game, server.library, attacks, false), "must block"));
}

TEST_F(CombatTest, FaceDownBlockerNamesNoFace)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *hidden = put(players[1], "Test Bear");
    put(players[2], "Test Fog Bank");
    attackAndAdvance({bear});
    hidden->setFaceDown(true);
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], hidden, 0, bear->getId(), ges), Response::RespContextError);
    const auto notices = noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(QString::fromStdString(notices.first().card_name()).isEmpty());
    EXPECT_FALSE(refusalOf(ges).contains("Test Bear")) << refusalOf(ges).toStdString();
}

TEST_F(CombatTest, FaceDownAttackerHasNoShadow)
{
    startGame();
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance({shade});
    shade->setFaceDown(true);
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], bear, 0, shade->getId(), ges), Response::RespOk);
}

TEST_F(CombatTest, OpponentScopedRestrictionWithThreePlayers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *veil = put(players[2], "Test Opp Veil");
    attackAndAdvance({bear});
    // p2's "You" is not the attacker's controller: nothing is banned.
    GameEventStorage ok;
    EXPECT_EQ(block(players[1], blocker, 0, bear->getId(), ok), Response::RespOk);
    GameEventStorage removed;
    ASSERT_EQ(block(players[1], blocker, 0, bear->getId(), removed, false, true), Response::RespOk);
    Q_UNUSED(veil);
    put(players[0], "Test Opp Veil");
    GameEventStorage refused;
    EXPECT_EQ(block(players[1], blocker, 0, bear->getId(), refused), Response::RespContextError);
}
