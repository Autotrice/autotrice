/** @file combat_test.cpp
 *  @brief Tests for combat slices S1 and S2: Command_DeclareAttacker, Command_DeclareBlocker, Command_ConfirmCombat,
 * the combat state's pruning hooks and its snapshot on reconnect. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
    {"ignoreforest", "Name:Test Ignore Forest\nManaCost:2\nTypes:Enchantment\nS:Mode$ IgnoreLandWalk | ValidKeyword$ "
                     "Landwalk:Forest\n"},
    // Forge-syntax scripts: Saga Creatures (webatrice #133).
    {"summon_bahamut",
     "Name:Test Saga Alpha\n"
     "ManaCost:9\n"
     "Types:Enchantment Creature Saga Dragon\n"
     "PT:9/9\n"
     "K:Chapter:4:DBDestroy,DBDestroy,DBDraw,DBDamage\n"
     "K:Flying\n"
     "SVar:DBDestroy:DB$ Destroy | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Permanent.nonLand | SpellDescription$ "
     "Destroy up to one target nonland permanent.\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 2 | SpellDescription$ Draw two cards.\n"
     "SVar:DBDamage:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ X | SpellDescription$ Mega Flare.\n"
     "SVar:X:Count$Valid Permanent.YouCtrl+Other$CardManaCost\n"},
    {"summon_choco_mog",
     "Name:Test Saga Bravo\n"
     "ManaCost:2 W\n"
     "Types:Enchantment Creature Saga Bird Moogle\n"
     "PT:3/3\n"
     "K:Chapter:4:DBStampede,DBStampede,DBStampede,DBStampede\n"
     "SVar:DBStampede:DB$ PumpAll | NumAtt$ +1 | ValidCards$ Creature.YouCtrl+Other | SpellDescription$ Stampede!\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"awakener", "Name:Test Awakener\nManaCost:2 G\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Forest.YouCtrl | AddType$ Creature\n"},
    {"tapper", "Name:Test Tapper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
               "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"vigtapper", "Name:Test Vigil Tapper\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Vigilance\n"
                  "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Wall", "Test Knight", "Test Walker", "Test Flyer", "Test Spider", "Test Ogre",
          "Test Shade", "Test Fog Bank", "Test Forestwalker", "Test Ignore Forest", "Test Awakener", "Test Tapper",
          "Test Vigil Tapper", "Test Saga Alpha", "Test Saga Bravo"}) {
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

    /// Moves the first card called @p name from hand or library to the battlefield. A permanent a test puts there
    /// counts as having been on the battlefield since the turn began (CR 302.6) unless @p sick is set.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE, bool sick = false)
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
                            moved->setSummoningSick(sick);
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

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }
};

/// webatrice #133: a Saga Creature (Enchantment Creature Saga) is a creature for attacking and blocking, and the
/// server records its script P/T when it enters the battlefield.
TEST_F(CombatTest, SagaCreaturesAttackAndBlock)
{
    startGame();
    Server_Card *bahamut = put(players[0], "Test Saga Alpha");
    Server_Card *choco = put(players[0], "Test Saga Bravo");
    Server_Card *theirBahamut = put(players[1], "Test Saga Alpha");
    Server_Card *theirChoco = put(players[1], "Test Saga Bravo");
    ASSERT_NE(bahamut, nullptr);
    ASSERT_NE(choco, nullptr);
    ASSERT_NE(theirBahamut, nullptr);
    ASSERT_NE(theirChoco, nullptr);
    {
        // The command wrapper recomputes statics after a move; a direct moveCard does not.
        GameEventStorage recompute;
        game->recomputeStatics(recompute);
    }
    EXPECT_EQ(bahamut->getPT(), "9/9");
    EXPECT_EQ(choco->getPT(), "3/3");

    game->setActivePhase(kDeclareAttackers);
    declareOk(bahamut);
    declareOk(choco);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage blockEges;
    EXPECT_EQ(block(players[1], theirBahamut, 0, bahamut->getId(), blockEges), Response::RespOk);
    EXPECT_EQ(block(players[1], theirChoco, 0, choco->getId(), blockEges), Response::RespOk);
    EXPECT_TRUE(noticesOf(blockEges, Event_GameLogNotice::COMBAT_REFUSED).isEmpty());
}

/// I9: attacking and blocking read the current types, so a land another permanent made a creature may attack and
/// block, and an ordinary land still may not.
TEST_F(CombatTest, AnAnimatedLandMayAttackAndBlock)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *theirForest = put(players[1], "Forest");
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(theirForest, nullptr);
    game->setActivePhase(kDeclareAttackers);
    {
        GameEventStorage ges;
        EXPECT_EQ(declare(players[0], forest, 1, ges), Response::RespContextError);
        EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED).size(), 1); // a plain land is no creature
    }
    EXPECT_EQ(attackCount(), 0);
    ASSERT_NE(put(players[0], "Test Awakener"), nullptr);
    ASSERT_NE(put(players[1], "Test Awakener"), nullptr);
    {
        GameEventStorage recompute;
        game->recomputeStatics(recompute);
    }
    declareOk(forest);
    EXPECT_EQ(attackCount(), 1);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage blockEges;
    EXPECT_EQ(block(players[1], theirForest, 0, forest->getId(), blockEges), Response::RespOk);
    EXPECT_TRUE(noticesOf(blockEges, Event_GameLogNotice::COMBAT_REFUSED).isEmpty());
    ASSERT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);
}

TEST_F(CombatTest, RefusedWhenTheGameDoesNotAutomate)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    EXPECT_EQ(declare(players[0], bear, 1, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(confirm(players[0], ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(attackCount(), 0);
}

TEST_F(CombatTest, DeclaringSetsAttackingAndTheCombatState)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    ASSERT_EQ(declare(players[0], bear, 1, ges), Response::RespOk);
    EXPECT_TRUE(bear->getAttacking());
    ASSERT_EQ(attackCount(), 1);
    const CombatAttack &attack = game->getCombat().getAttacks().first();
    EXPECT_EQ(attack.attackerPlayerId, 0);
    EXPECT_EQ(attack.attackerCardId, bear->getId());
    EXPECT_EQ(attack.defenderPlayerId, 1);
    EXPECT_EQ(attack.defenderCardId, -1);
    const auto changed = combatEventsOf(ges);
    ASSERT_EQ(changed.size(), 1);
    ASSERT_EQ(changed.first().combat().attack_size(), 1);
    EXPECT_EQ(changed.first().combat().attack(0).defender_player_id(), 1);
    EXPECT_FALSE(changed.first().combat().attackers_confirmed());
}

TEST_F(CombatTest, RefusalsAreNoticesThatChangeNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[0], "Test Wall");
    Server_Card *land = put(players[0], "Forest");
    Server_Card *theirBear = put(players[1], "Test Bear");
    Server_Card *theirWalker = put(players[1], "Test Walker");
    Server_Card *tapped = put(players[0], "Test Bear");
    GameEventStorage tapEges;
    players[0]->setCardAttrHelper(tapEges, 0, ZoneNames::TABLE, tapped->getId(), AttrTapped, "1");

    // Wrong step
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    EXPECT_EQ(declare(players[0], bear, 1, ges), Response::RespContextError);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_TRUE(combatEventsOf(ges).isEmpty());

    game->setActivePhase(kDeclareAttackers);
    for (const Server_Card *refused : {wall, land, tapped}) {
        GameEventStorage g;
        EXPECT_EQ(declare(players[0], refused, 1, g), Response::RespContextError) << refused->getName().toStdString();
        EXPECT_EQ(noticesOf(g, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
        EXPECT_FALSE(refused->getAttacking());
    }
    {
        // Not the active player, a creature that isn't yours, yourself, a plain creature as the target
        GameEventStorage g;
        EXPECT_EQ(declare(players[1], theirBear, 0, g), Response::RespContextError);
        EXPECT_EQ(declare(players[0], bear, 0, g), Response::RespContextError);
        EXPECT_EQ(declare(players[0], bear, 1, g, theirBear->getId()), Response::RespContextError);
        EXPECT_EQ(declare(players[0], bear, 1, g, 9999, true), Response::RespContextError);
        EXPECT_EQ(declare(players[0], bear, 7, g, -1, true), Response::RespContextError);
        EXPECT_EQ(noticesOf(g, Event_GameLogNotice::COMBAT_REFUSED).size(), 5);
    }
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_FALSE(theirBear->getAttacking());
    EXPECT_EQ(attackCount(), 0);
    EXPECT_FALSE(game->getCombat().isActive());
    Q_UNUSED(theirWalker);
}

TEST_F(CombatTest, ForceDeclaresWhenACheckFails)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    EXPECT_EQ(declare(players[0], wall, 2, ges, -1, true), Response::RespOk);
    EXPECT_TRUE(wall->getAttacking());
    EXPECT_EQ(attackCount(), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED).isEmpty());
}

// CR 302.6: a creature that entered this turn (or changed controller) can't attack without haste. It is reported as
// an advisory issue, never a refusal: the client warns and the player may still declare it.
TEST_F(CombatTest, SummoningSickCreatureIsAnIssueNotARefusal)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE, true);
    ASSERT_TRUE(bear->getSummoningSick());
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    EXPECT_EQ(declare(players[0], bear, 1, ges), Response::RespOk);
    EXPECT_TRUE(bear->getAttacking());
    const auto changed = combatEventsOf(ges);
    ASSERT_EQ(changed.size(), 1);
    ASSERT_GT(changed.first().combat().issue_size(), 0);
    EXPECT_NE(QString::fromStdString(changed.first().combat().issue(0).reason()).indexOf("summoning sick"), -1);
}

TEST_F(CombatTest, PlaneswalkerCanBeAttackedAndRetargeted)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    ASSERT_EQ(attackCount(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, walker->getId());
    declareOk(bear, 2); // declaring again retargets
    ASSERT_EQ(attackCount(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 2);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderCardId, -1);
}

TEST_F(CombatTest, RemoveTakesTheCreatureOutOfCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ASSERT_EQ(declare(players[0], bear, -1, ges, -1, false, true), Response::RespOk);
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_EQ(attackCount(), 0);
    EXPECT_EQ(combatEventsOf(ges).size(), 1);
}

TEST_F(CombatTest, ConfirmTapsAllButVigilanceAndUnconfirmUntaps)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[0], "Test Knight");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    declareOk(knight, 2);

    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(knight->getTapped());
    EXPECT_TRUE(game->getCombat().getAttackersConfirmed());
    ASSERT_EQ(combatEventsOf(ges).size(), 1);
    EXPECT_TRUE(combatEventsOf(ges).first().combat().attackers_confirmed());

    // Locked: the declaration can't change until it is unconfirmed
    GameEventStorage locked;
    EXPECT_EQ(declare(players[0], bear, 1, locked, -1, false, true), Response::RespContextError);
    EXPECT_EQ(noticesOf(locked, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    EXPECT_EQ(attackCount(), 2);
    GameEventStorage again;
    EXPECT_EQ(confirm(players[0], again), Response::RespContextError);

    GameEventStorage undo;
    ASSERT_EQ(confirm(players[0], undo, true), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(game->getCombat().getAttackersConfirmed());
    EXPECT_EQ(attackCount(), 2);
}

/// Offered "becomes tapped" triggers on @p player's stack, by source name.
static int tapOffersOf(Server_Player *player, const QString &name)
{
    int count = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        count += card->isOfferedTrigger() && card->getName() == name ? 1 : 0;
    }
    return count;
}

TEST_F(CombatTest, ConfirmingAttackersOffersTapsTriggersOfThoseThatTapped)
{
    startGame();
    Server_Card *tapper = put(players[0], "Test Tapper");
    Server_Card *vigilant = put(players[0], "Test Vigil Tapper");
    game->setActivePhase(kDeclareAttackers);
    declareOk(tapper);
    declareOk(vigilant);
    EXPECT_EQ(tapOffersOf(players[0], "Test Tapper"), 0) << "declaring alone taps nothing";

    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    EXPECT_TRUE(tapper->getTapped());
    EXPECT_FALSE(vigilant->getTapped());
    EXPECT_EQ(tapOffersOf(players[0], "Test Tapper"), 1) << "it tapped to attack";
    EXPECT_EQ(tapOffersOf(players[0], "Test Vigil Tapper"), 0) << "vigilance: it never tapped";
}

TEST_F(CombatTest, AnAttackerTappedBeforeConfirmingDoesNotTriggerAgain)
{
    startGame();
    Server_Card *tapper = put(players[0], "Test Tapper");
    game->setActivePhase(kDeclareAttackers);
    declareOk(tapper);
    GameCommand command;
    auto *tap = command.MutableExtension(Command_SetCardAttr::ext);
    tap->set_zone(ZoneNames::TABLE);
    tap->set_card_id(tapper->getId());
    tap->set_attribute(AttrTapped);
    tap->set_attr_value("1");
    ResponseContainer rc(0);
    GameEventStorage byHand;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, byHand), Response::RespOk);
    ASSERT_TRUE(tapper->getTapped());
    EXPECT_EQ(tapOffersOf(players[0], "Test Tapper"), 1) << "tapping by hand offers it once";

    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    EXPECT_EQ(tapOffersOf(players[0], "Test Tapper"), 1) << "already tapped: confirming taps nothing";
}

TEST_F(CombatTest, OnlyTheActivePlayerConfirms)
{
    startGame();
    put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    GameEventStorage ges;
    EXPECT_EQ(confirm(players[1], ges), Response::RespContextError);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    EXPECT_FALSE(game->getCombat().getAttackersConfirmed());
}

TEST_F(CombatTest, UntappingByHandStillWorksAfterConfirm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    GameEventStorage hand;
    EXPECT_EQ(players[0]->setCardAttrHelper(hand, 0, ZoneNames::TABLE, bear->getId(), AttrTapped, "0"),
              Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(CombatTest, SettingAttackingOffByHandTakesTheCreatureOutOfCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->setCardAttrHelper(ges, 0, ZoneNames::TABLE, bear->getId(), AttrAttacking, "0"),
              Response::RespOk);
    EXPECT_EQ(attackCount(), 0);
    EXPECT_EQ(combatEventsOf(ges).size(), 1);
}

TEST_F(CombatTest, AttackingByHandWorksWithoutCombatState)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->setCardAttrHelper(ges, 0, ZoneNames::TABLE, bear->getId(), AttrAttacking, "1"),
              Response::RespOk);
    EXPECT_TRUE(bear->getAttacking());
    EXPECT_FALSE(game->getCombat().isActive());
    EXPECT_TRUE(combatEventsOf(ges).isEmpty());
}

TEST_F(CombatTest, LeavingTheBattlefieldLeavesCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    declareOk(other, 1, walker->getId());
    ASSERT_EQ(attackCount(), 2);

    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(bear->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(attackCount(), 1);
    EXPECT_FALSE(combatEventsOf(ges).isEmpty());

    // An attacked planeswalker that leaves keeps the creature attacking (CR 506.4c): nothing is left to damage.
    GameEventStorage ges2;
    CardToMove walkerMove;
    walkerMove.set_card_id(walker->getId());
    ASSERT_EQ(players[1]->moveCard(ges2, zone(players[1], ZoneNames::TABLE), {&walkerMove},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(attackCount(), 1);
    EXPECT_TRUE(other->getAttacking());
}

// CR 506.4c / 510.1b: an attacker whose planeswalker left is still an attacking creature; it assigns no damage.
TEST_F(CombatTest, AttackerStaysAttackingWhenItsPlaneswalkerLeaves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(walker->getId());
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(attackCount(), 1) << "the attack is kept, it just has nothing to damage";
    EXPECT_TRUE(bear->getAttacking());
}

TEST_F(CombatTest, AttackerKeepsNoAttackingFlagWhenItsDefenderConcedes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1);
    GameEventStorage ges;
    Command_Concede cmd;
    ResponseContainer rc(0);
    ASSERT_EQ(players[1]->cmdConcede(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(attackCount(), 0);
    EXPECT_FALSE(bear->getAttacking());
}

TEST_F(CombatTest, ResetClearsEveryAttackingFlagOnTheTable)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *byHand = put(players[2], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1);
    GameEventStorage hand;
    ASSERT_EQ(players[2]->setCardAttrHelper(hand, 2, ZoneNames::TABLE, byHand->getId(), AttrAttacking, "1"),
              Response::RespOk);
    game->setActivePhase(kMain2);
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_FALSE(byHand->getAttacking());
}

TEST_F(CombatTest, LeavingTheCombatPhasesClearsTheCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kMain2);
    EXPECT_FALSE(game->getCombat().isActive());
    EXPECT_FALSE(bear->getAttacking());
}

TEST_F(CombatTest, ChangingTheTurnClearsTheCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    game->nextTurn();
    EXPECT_FALSE(game->getCombat().isActive());
    EXPECT_FALSE(bear->getAttacking());
}

TEST_F(CombatTest, ADefenderWhoConcedesDropsOutOfTheCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[0], "Test Knight");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1);
    declareOk(knight, 2);
    GameEventStorage ges;
    Command_Concede cmd;
    ResponseContainer rc(0);
    ASSERT_EQ(players[1]->cmdConcede(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(attackCount(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().defenderPlayerId, 2);
    // and a conceded player can't be attacked
    GameEventStorage g;
    EXPECT_EQ(declare(players[0], bear, 1, g), Response::RespContextError);
}

TEST_F(CombatTest, ReconnectCarriesTheCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1, walker->getId());
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);

    ResponseContainer rc(1);
    game->createGameJoinedEvent(players[2], rc, true);
    bool sawState = false;
    for (const auto &item : rc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *gec = static_cast<const GameEventContainer *>(item.second);
        for (int i = 0; i < gec->event_list_size(); ++i) {
            if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
            sawState = true;
            ASSERT_TRUE(state.has_combat());
            ASSERT_EQ(state.combat().attack_size(), 1);
            EXPECT_EQ(state.combat().attack(0).attacker_card_id(), bear->getId());
            EXPECT_EQ(state.combat().attack(0).defender_card_id(), walker->getId());
            EXPECT_TRUE(state.combat().attackers_confirmed());
        }
    }
    EXPECT_TRUE(sawState);
}

} // namespace

TEST_F(CombatTest, BlockersAreRecordedAndSent)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *theirBear = put(players[1], "Test Bear");
    attackAndAdvance({bear});

    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    ASSERT_EQ(block(players[1], theirBear, 0, bear->getId(), ges), Response::RespOk);
    const CombatAttack *attack = game->getCombat().findAttack(0, bear->getId());
    ASSERT_NE(attack, nullptr);
    ASSERT_EQ(attack->blockers.size(), 2);
    EXPECT_EQ(attack->blockers[0], qMakePair(1, wall->getId()));
    EXPECT_EQ(attack->blockers[1], qMakePair(1, theirBear->getId()));
    const auto changed = combatEventsOf(ges);
    ASSERT_EQ(changed.size(), 2);
    EXPECT_EQ(changed.last().combat().attack(0).blocker_size(), 2);

    GameEventStorage removal;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), removal, false, true), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
}

TEST_F(CombatTest, BlockRefusalsAreNoticesThatChangeNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *land = put(players[1], "Forest");
    Server_Card *thirdWall = put(players[2], "Test Wall");
    Server_Card *idle = put(players[0], "Test Knight");
    attackAndAdvance({bear});

    auto refused = [&](Server_Player *who, const Server_Card *card, int ap, int ac) {
        GameEventStorage ges;
        EXPECT_EQ(block(who, card, ap, ac, ges), Response::RespContextError);
        EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
        EXPECT_TRUE(combatEventsOf(ges).isEmpty());
    };
    refused(players[1], land, 0, bear->getId());      // not a creature
    refused(players[2], thirdWall, 0, bear->getId()); // not the attacked player
    refused(players[1], wall, 0, idle->getId());      // not attacking
    refused(players[0], idle, 0, bear->getId());      // blocking your own attacker
    wall->setTapped(true);
    refused(players[1], wall, 0, bear->getId()); // tapped
    wall->setTapped(false);
    refused(players[1], wall, 0, bear->getId() + 100); // no such attacker
    GameEventStorage wrongStep;
    game->setActivePhase(kDeclareAttackers);
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), wrongStep), Response::RespContextError);
    GameEventStorage forced;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), forced, true), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
}

TEST_F(CombatTest, RefusedWhenBlockingDoesNotAutomate)
{
    startGame(false);
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], wall, 0, 1, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(confirmBlocks(players[1], ges), Response::RespFunctionNotAllowed);
}

TEST_F(CombatTest, FlyingNeedsFlyingOrReach)
{
    startGame();
    Server_Card *flyer = put(players[0], "Test Flyer");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({flyer});
    GameEventStorage no;
    EXPECT_EQ(block(players[1], wall, 0, flyer->getId(), no), Response::RespContextError);
    EXPECT_EQ(noticesOf(no, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    GameEventStorage yes;
    EXPECT_EQ(block(players[1], spider, 0, flyer->getId(), yes), Response::RespOk);
}

TEST_F(CombatTest, AnotherBlockMovesTheBlocker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[0], "Test Knight");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear, knight});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    ASSERT_EQ(block(players[1], wall, 0, knight->getId(), ges), Response::RespOk);
    EXPECT_TRUE(game->getCombat().findAttack(0, bear->getId())->blockers.isEmpty());
    EXPECT_EQ(game->getCombat().findAttack(0, knight->getId())->blockers.size(), 1);
}

TEST_F(CombatTest, MenaceIsCheckedAtConfirm)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *theirBear = put(players[1], "Test Bear");
    attackAndAdvance({ogre});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, ogre->getId(), ges), Response::RespOk);

    GameEventStorage refusedGes;
    EXPECT_EQ(confirmBlocks(players[1], refusedGes), Response::RespContextError);
    EXPECT_EQ(noticesOf(refusedGes, Event_GameLogNotice::COMBAT_REFUSED).size(), 1);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());

    ASSERT_EQ(block(players[1], theirBear, 0, ogre->getId(), ges), Response::RespOk);
    GameEventStorage ok;
    ASSERT_EQ(confirmBlocks(players[1], ok), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    ASSERT_EQ(combatEventsOf(ok).size(), 1);
    EXPECT_TRUE(combatEventsOf(ok).first().combat().blockers_confirmed());
}

TEST_F(CombatTest, ForceConfirmsDespiteMenace)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({ogre});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, ogre->getId(), ges), Response::RespOk);
    EXPECT_EQ(confirmBlocks(players[1], ges, false, true), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
}

TEST_F(CombatTest, ConfirmLocksBlocksAndUnconfirmReopens)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], ges), Response::RespOk);

    GameEventStorage again;
    EXPECT_EQ(confirmBlocks(players[1], again), Response::RespContextError);
    GameEventStorage locked;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), locked, false, true), Response::RespContextError);
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId())->blockers.size(), 1);
    // The attackers can't be unconfirmed once blocks are locked
    GameEventStorage attackers;
    EXPECT_EQ(confirm(players[0], attackers, true), Response::RespContextError);

    GameEventStorage undo;
    ASSERT_EQ(confirmBlocks(players[1], undo, true), Response::RespOk);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    GameEventStorage removal;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), removal, false, true), Response::RespOk);
}

TEST_F(CombatTest, EachDefenderConfirmsTheirOwnBlocks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[0], "Test Knight");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *otherWall = put(players[2], "Test Wall");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1);
    declareOk(knight, 2);
    GameEventStorage attackers;
    ASSERT_EQ(confirm(players[0], attackers), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(confirmBlocks(players[1], first), Response::RespOk);
    // One of two defenders: blocks are not locked for everyone yet
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(game->getCombat().getBlockConfirmedBy(), QSet<int>({1}));
    ASSERT_EQ(combatEventsOf(first).size(), 1);
    const auto info = combatEventsOf(first).first().combat();
    EXPECT_FALSE(info.blockers_confirmed());
    ASSERT_EQ(info.blockers_confirmed_player_id_size(), 1);
    EXPECT_EQ(info.blockers_confirmed_player_id(0), 1);

    // The confirmed defender's blocks are locked; the other defender still declares theirs
    GameEventStorage locked;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), locked, false, true), Response::RespContextError);
    GameEventStorage again;
    EXPECT_EQ(confirmBlocks(players[1], again), Response::RespContextError);
    GameEventStorage other;
    ASSERT_EQ(block(players[2], otherWall, 0, knight->getId(), other), Response::RespOk);
    // The attackers can't be unconfirmed once any defender locked their blocks
    GameEventStorage unconfirmAttackers;
    EXPECT_EQ(confirm(players[0], unconfirmAttackers, true), Response::RespContextError);
    // The other defender hasn't confirmed, so they can't unconfirm
    GameEventStorage notYet;
    EXPECT_EQ(confirmBlocks(players[2], notYet, true), Response::RespContextError);

    GameEventStorage last;
    ASSERT_EQ(confirmBlocks(players[2], last), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(game->getCombat().getBlockConfirmedBy(), QSet<int>({1, 2}));

    // Unconfirming reopens only that defender's blocks
    GameEventStorage undo;
    ASSERT_EQ(confirmBlocks(players[2], undo, true), Response::RespOk);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(game->getCombat().getBlockConfirmedBy(), QSet<int>({1}));
    GameEventStorage stillLocked;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), stillLocked, false, true), Response::RespContextError);
    GameEventStorage reopened;
    EXPECT_EQ(block(players[2], otherWall, 0, knight->getId(), reopened, false, true), Response::RespOk);
}

TEST_F(CombatTest, BlocksLockWhenTheLastUnconfirmedDefenderDropsOut)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[0], "Test Knight");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear, 1);
    declareOk(knight, 2);
    GameEventStorage attackers;
    ASSERT_EQ(confirm(players[0], attackers), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    GameEventStorage ges;
    ASSERT_EQ(confirmBlocks(players[1], ges), Response::RespOk);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    // The only attack on player 2 ends (the knight leaves the battlefield)
    GameEventStorage left;
    combat::cardLeft(game, left, 0, knight->getId());
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    ASSERT_FALSE(combatEventsOf(left).isEmpty());
    EXPECT_TRUE(combatEventsOf(left).last().combat().blockers_confirmed());
}

TEST_F(CombatTest, OnlyAnAttackedPlayerConfirmsBlocksAfterTheAttackers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage early;
    EXPECT_EQ(confirmBlocks(players[1], early), Response::RespContextError); // attackers not confirmed
    game->setActivePhase(kDeclareAttackers);
    declareOk(bear);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage bystander;
    EXPECT_EQ(confirmBlocks(players[2], bystander), Response::RespContextError);
    GameEventStorage active;
    EXPECT_EQ(confirmBlocks(players[0], active), Response::RespContextError);
    GameEventStorage defender;
    EXPECT_EQ(confirmBlocks(players[1], defender), Response::RespOk);
}

TEST_F(CombatTest, UncheckedEvasionAndStaticsAreIssuesThatNeverBlock)
{
    startGame();
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *wall = put(players[1], "Test Wall");
    put(players[2], "Test Fog Bank");
    attackAndAdvance({shade});
    GameEventStorage ges;
    // ILLEGAL-BLOCKS: both are certain now, so the block is refused unless forced (and then it is listed).
    GameEventStorage refused;
    ASSERT_EQ(block(players[1], wall, 0, shade->getId(), refused), Response::RespContextError);
    ASSERT_EQ(block(players[1], wall, 0, shade->getId(), ges, true), Response::RespOk);
    const auto changed = combatEventsOf(ges);
    ASSERT_EQ(changed.size(), 1);
    const ServerInfo_Combat &info = changed.first().combat();
    ASSERT_EQ(info.issue_size(), 2);
    EXPECT_EQ(info.issue(0).card_id(), shade->getId());
    EXPECT_NE(QString::fromStdString(info.issue(0).reason()).indexOf("Shadow"), -1);
    // The CantBlock static now names the blocker it applies to (CR-S2b), not its own source.
    EXPECT_EQ(info.issue(1).player_id(), 1);
    EXPECT_EQ(info.issue(1).card_id(), wall->getId());
    EXPECT_NE(QString::fromStdString(info.issue(1).reason()).indexOf("because of Test Fog Bank"), -1);
    GameEventStorage confirmed;
    EXPECT_EQ(confirmBlocks(players[1], confirmed), Response::RespOk);
}

TEST_F(CombatTest, ABlockerThatLeavesDropsOutOfTheBlock)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    GameEventStorage left;
    combat::cardLeft(game, left, 1, wall->getId());
    EXPECT_TRUE(game->getCombat().findAttack(0, bear->getId())->blockers.isEmpty());
    EXPECT_EQ(combatEventsOf(left).size(), 1);
}

TEST_F(CombatTest, IgnoreLandWalkSuppressesForestwalkEvasionIssueInCombat)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Forestwalker");
    Server_Card *wall = put(players[1], "Test Wall");
    put(players[1], "Forest");
    attackAndAdvance({walker});

    // Without IgnoreLandWalk, Forestwalk evasion issue is reported when Forest defends.
    GameEventStorage blockedWithWalk;
    // ILLEGAL-BLOCKS: refused, so the walk's issue is read from a forced block.
    GameEventStorage refusedWalk;
    ASSERT_EQ(block(players[1], wall, 0, walker->getId(), refusedWalk), Response::RespContextError);
    ASSERT_EQ(block(players[1], wall, 0, walker->getId(), blockedWithWalk, true), Response::RespOk);
    const auto withWalkEvents = combatEventsOf(blockedWithWalk);
    ASSERT_EQ(withWalkEvents.size(), 1);
    EXPECT_GT(withWalkEvents.first().combat().issue_size(), 0);

    // Remove block, place Test Ignore Forest, and re-block: landwalk evasion issue is suppressed.
    GameEventStorage unblocked;
    ASSERT_EQ(block(players[1], wall, 0, walker->getId(), unblocked, false, true), Response::RespOk);
    Server_Card *ignore = put(players[2], "Test Ignore Forest");
    ASSERT_NE(ignore, nullptr);
    GameEventStorage ignoredGes;
    ASSERT_EQ(block(players[1], wall, 0, walker->getId(), ignoredGes), Response::RespOk);
    const auto ignoredEvents = combatEventsOf(ignoredGes);
    ASSERT_EQ(ignoredEvents.size(), 1);
    EXPECT_EQ(ignoredEvents.first().combat().issue_size(), 0);
}
