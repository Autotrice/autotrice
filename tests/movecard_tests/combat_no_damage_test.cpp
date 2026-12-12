/** @file combat_no_damage_test.cpp
 *  @brief Tests for `Mode$ AssignNoCombatDamage`: a creature assigns no combat damage. Scripts are made-up cards in
 * Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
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
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"duelist", "Name:Test Duelist\nManaCost:2 W\nTypes:Creature Knight\nPT:3/1\n"},
    {"star", "Name:Test Star\nManaCost:1 G\nTypes:Creature Wurm\nPT:*/2\n"},
    {"hush", "Name:Test Hush\nManaCost:W\nTypes:Enchantment\nS:Mode$ AssignNoCombatDamage | ValidCard$ Creature.YouCtrl\n"},
    {"presyes", "Name:Test Presyes\nManaCost:W\nTypes:Enchantment\n"
                "S:Mode$ AssignNoCombatDamage | ValidCard$ Creature | IsPresent$ Card.Self | PresentCompare$ GE1\n"},
    {"presno", "Name:Test Presno\nManaCost:W\nTypes:Enchantment\n"
               "S:Mode$ AssignNoCombatDamage | ValidCard$ Creature | IsPresent$ Card.Self | PresentCompare$ GE9\n"},
    {"turn", "Name:Test Turn\nManaCost:W\nTypes:Enchantment\n"
             "S:Mode$ AssignNoCombatDamage | Condition$ PlayerTurn | ValidCard$ Creature\n"},
    {"bogus", "Name:Test Bogus\nManaCost:W\nTypes:Enchantment\n"
              "S:Mode$ AssignNoCombatDamage | Condition$ Bogus | ValidCard$ Creature\n"},
    {"mute", "Name:Test Mute\nManaCost:W\nTypes:Enchantment\n"
             "S:Mode$ AssignNoCombatDamage | ValidCard$ Creature.Knight+YouCtrl\n"},
    {"oath", "Name:Test Oath\nManaCost:W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Nod\n"
             "SVar:Nod:Mode$ AssignNoCombatDamage | ValidCard$ Creature.YouCtrl\n"},
    {"selfoath", "Name:Test Selfoath\nManaCost:W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Nod\n"
                 "SVar:Nod:Mode$ AssignNoCombatDamage | ValidCard$ Card.EffectSource\n"},
    {"mark", "Name:Test Mark\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
             "StaticAbilities$ Nod | RememberObjects$ Targeted\n"
             "SVar:Nod:Mode$ AssignNoCombatDamage | ValidCard$ Card.IsRemembered\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Wall", "Test Spider", "Test Duelist", "Test Hush", "Test Presyes", "Test Presno", "Test Turn", "Test Bogus", "Test Mute", "Test Oath", "Test Selfoath", "Test Mark"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class NoCombatDamageTest : public ::testing::Test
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

    bool commanderRules = false;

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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"},    {"Test Ogre", "3/3"},     {"Test Striker", "2/2"},
                                {"Test Duelist", "3/1"}, {"Test Vampire", "2/3"},  {"Test Plague Rat", "2/2"},
                                {"Test Toxic", "1/1"},   {"Test Star", "*/2"},     {"Test Wall", "0/4"},
                                {"Test Spider", "1/3"},  {"Test Trampler", "4/4"}, {"Test Assassin", "1/1"},
                                {"Test Golem", "3/3"}};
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

    static Response::ResponseCode block(Server_Player *player,
                                        const Server_Card *card,
                                        int attackerPlayer,
                                        int attackerCard,
                                        GameEventStorage &ges,
                                        bool force = false,
                                        bool remove = false)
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

};

static Response::ResponseCode dealDamage(Server_Player *player)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage cmd;
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

} // namespace

namespace
{
void resolveSpell(Server_Player *player, Server_Card *spell, GameEventStorage &r)
{
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(player->cmdResolveCard(resolve, rc, r), Response::RespOk);
}
} // namespace

TEST_F(NoCombatDamageTest, PrintedStaticStopsOnlyMatchingCreatures)
{
    startGame();
    put(players[0], "Test Hush");
    Server_Card *duelist = put(players[0], "Test Duelist");
    attackAndAdvance({duelist});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(NoCombatDamageTest, ABlockedCreatureStillTakesDamage)
{
    startGame();
    put(players[0], "Test Hush");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Spider");
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 1);
}

TEST_F(NoCombatDamageTest, TheirCreaturesAreNotMatchedByYouCtrl)
{
    startGame();
    put(players[1], "Test Hush");
    Server_Card *duelist = put(players[0], "Test Duelist");
    attackAndAdvance({duelist});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}

namespace
{
Response::ResponseCode makeArrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}
} // namespace

/// Attacks with @p duelist unblocked and returns the life total of player 1.
#define UNBLOCKED_LIFE_AFTER_ATTACK(...)                                                                               \
    do {                                                                                                               \
        attackAndAdvance({__VA_ARGS__});                                                                               \
        GameEventStorage c_;                                                                                           \
        ASSERT_EQ(confirmBlocks(players[1], c_), Response::RespOk);                                                    \
        ASSERT_EQ(dealDamage(players[0]), Response::RespOk);                                                           \
    } while (0)

TEST_F(NoCombatDamageTest, ASatisfiedPresenceConditionApplies)
{
    startGame();
    put(players[0], "Test Presyes");
    Server_Card *duelist = put(players[0], "Test Duelist");
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(NoCombatDamageTest, AnUnmetPresenceConditionDoesNotApply)
{
    startGame();
    put(players[0], "Test Presno");
    Server_Card *duelist = put(players[0], "Test Duelist");
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}

TEST_F(NoCombatDamageTest, APlayerTurnConditionAppliesOnlyOnItsControllersTurn)
{
    startGame();
    put(players[0], "Test Turn"); // player 0 is the active player
    Server_Card *duelist = put(players[0], "Test Duelist");
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "their turn: applies";
}

TEST_F(NoCombatDamageTest, APlayerTurnConditionDoesNotApplyOnAnotherTurn)
{
    startGame();
    put(players[1], "Test Turn"); // its controller is not the active player
    Server_Card *duelist = put(players[0], "Test Duelist");
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}

TEST_F(NoCombatDamageTest, AnUnsupportedConditionIsNotAppliedAndIsReportedAsManual)
{
    startGame();
    put(players[0], "Test Bogus");
    Server_Card *duelist = put(players[0], "Test Duelist");
    attackAndAdvance({duelist});
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = duelist->getId();
    attack.defenderPlayerId = 1;
    QStringList reasons;
    for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, false)) {
        reasons.append(issue.reason);
    }
    EXPECT_TRUE(reasons.join("|").contains("can't evaluate")) << reasons.join("|").toStdString();
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "never applied";
}

TEST_F(NoCombatDamageTest, ASingleBlockerAssignsNoDamage)
{
    startGame();
    put(players[1], "Test Hush");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0) << "the blocker deals none";
    EXPECT_EQ(spider->getDamage(), 2) << "the attacker still does";
}

TEST_F(NoCombatDamageTest, OnlyTheMatchingBlockerOfSeveralAssignsNone)
{
    startGame();
    put(players[1], "Test Mute"); // their Knights only
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    Server_Card *duelist = put(players[1], "Test Duelist");
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], duelist, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 1) << "the spider's 1; the muted 3/1 Knight deals none";
}

TEST_F(NoCombatDamageTest, AMutedBlockerDoesNotStopAnUnblockedAttacker)
{
    startGame();
    put(players[1], "Test Hush");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({bear, duelist});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "the unblocked attacker connects";
}

TEST_F(NoCombatDamageTest, AnEffectGrantsItAndUndoRestoresDamage)
{
    startGame();
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spell = put(players[0], "Test Oath", ZoneNames::STACK);
    GameEventStorage r;
    resolveSpell(players[0], spell, r);
    GameEventStorage u;
    Command_UndoResolve undo;
    ResponseContainer urc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u), Response::RespOk);
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "undone: damage is dealt";
}

TEST_F(NoCombatDamageTest, AnEffectStopsDamageUntilItEnds)
{
    startGame();
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spell = put(players[0], "Test Oath", ZoneNames::STACK);
    GameEventStorage r;
    resolveSpell(players[0], spell, r);
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "while the effect lasts";
    game->setActivePlayer(1); // the turn ends, and with it the effect
    game->setActivePlayer(0);
    Server_Card *bear = put(players[0], "Test Bear");
    UNBLOCKED_LIFE_AFTER_ATTACK(bear);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2) << "damage resumes";
}

TEST_F(NoCombatDamageTest, AnEffectSourceShapeMatchesOnlyTheSourceCard)
{
    startGame();
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spell = put(players[0], "Test Selfoath", ZoneNames::STACK);
    GameEventStorage r;
    resolveSpell(players[0], spell, r);
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "the creature is not the effect's source";
}

TEST_F(NoCombatDamageTest, ARememberedShapeMutesOnlyTheTargetAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(makeArrow(players[0], spell, duelist), Response::RespOk);
    GameEventStorage r;
    resolveSpell(players[0], spell, r);
    UNBLOCKED_LIFE_AFTER_ATTACK(bear, duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2) << "only the remembered 3/1 is muted";
}

TEST_F(NoCombatDamageTest, UndoingARememberedShapeRestoresDamage)
{
    startGame();
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(makeArrow(players[0], spell, duelist), Response::RespOk);
    GameEventStorage r;
    resolveSpell(players[0], spell, r);
    GameEventStorage u;
    Command_UndoResolve undo;
    ResponseContainer urc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u), Response::RespOk);
    UNBLOCKED_LIFE_AFTER_ATTACK(duelist);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}
