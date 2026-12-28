/** @file train_t8_718_combat_statics_test.cpp
 *  @brief t8-718: the combat statics CanAttackIfHaste, BlockTapped, CanBlockIfReach, PlayerMustAttack and
 *         CanAttackDefender's ValidAttacked$ are read (made-up scripts only); a form the server can't judge stays
 *         refused.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"trove", "Name:Test Trove\nManaCost:2 B\nTypes:Enchantment\nS:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | "
              "MustAttack$ You,Planeswalker.YouCtrl\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:4\n"},
    {"walker", "Name:Test Walker\nManaCost:2 W\nTypes:Planeswalker Tester\nLoyalty:4\n"},
    {"brute", "Name:Test Brute\nManaCost:4 R\nTypes:Creature Orc Warrior\nPT:5/4\n"
              "S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl\n"},
    {"wall", "Name:Test Wall\nManaCost:3\nTypes:Artifact Creature Wall\nPT:2/5\nK:Defender\n"
             "S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.attackedYouTheirLastTurn\n"},
    {"usher", "Name:Test Usher\nManaCost:2 W\nTypes:Creature Human Advisor\nPT:2/1\n"
              "S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl\n"},
    {"hunter", "Name:Test Hunter\nManaCost:W\nTypes:Creature Human Warrior\nPT:2/1\n"
               "S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self\n"},
    {"dragon", "Name:Test Dragon\nManaCost:4 R R\nTypes:Creature Dragon\nPT:4/4\nK:Flying\n"},
    {"seeker", "Name:Test Seeker\nManaCost:3 R\nTypes:Creature Demon\nPT:4/3\n"
               "S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent\n"},
    {"fence", "Name:Test Fence\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ CantAttack | ValidCard$ Creature | Target$ You,Planeswalker.YouCtrl\n"},
    {"lord", "Name:Test Lord\nManaCost:4 R R R\nTypes:Creature Human\nPT:7/7\n"
             "S:Mode$ CanAttackIfHaste | ValidCard$ Card.Self+!ThisTurnEntered\n"},
    {"vigor", "Name:Test Vigor\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
              "S:Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Trove", "Test Siege", "Test Walker", "Test Brute", "Test Wall", "Test Usher",
                             "Test Hunter", "Test Dragon", "Test Seeker", "Test Fence", "Test Fence", "Test Lord", "Test Vigor"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatStaticsTest : public ::testing::Test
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

    static Response::ResponseCode
    declare(Server_Player *player, const Server_Card *card, int defender, const Server_Card *target = nullptr)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(target ? target->getId() : -1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode block(Server_Player *player, const Server_Card *card, const Server_Card *attacker)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attacker->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    /// Declares @p attacker at player 1, confirms and moves to the declare blockers step.
    void attackAndAdvance(const Server_Card *attacker)
    {
        game->setActivePhase(5);
        ASSERT_EQ(declare(players[0], attacker, 1), Response::RespOk);
        Command_ConfirmCombat confirm;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
    }

    bool sickIssue() const
    {
        for (const CombatIssue &issue : game->getCombat().getIssues()) {
            if (issue.reason.contains("summoning sick")) {
                return true;
            }
        }
        return false;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }
};

using namespace rules;

FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *staticLine)
{
    const FaceSupport s = supportOf(staticLine);
    return !s.vetoed;
}

CombatRestriction parsed(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return CombatRestriction::parse(CardScript::parse(text).faces[0].statics.value(0));
}
} // namespace

TEST(T8CombatStatics, HasteAttackIsReadWithItsCardAndTargetFilters)
{
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Card.Self+!ThisTurnEntered"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl"));
    EXPECT_EQ(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").kind,
              CombatRestriction::HasteAttack);
    EXPECT_TRUE(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").hasteOpponentsOnly);
    // A target filter the server can't judge stays refused.
    EXPECT_FALSE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Player.Other"));
}

TEST(T8CombatStatics, BlockTappedAndReachBlockAreRead)
{
    EXPECT_TRUE(supported("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl").kind, CombatRestriction::BlockTapped);
    EXPECT_TRUE(supported("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self"));
    EXPECT_EQ(parsed("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self").kind,
              CombatRestriction::ReachBlock);
}

TEST(T8CombatStatics, PlayerMustAttackIsReadForOpponentsOnly)
{
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent"));
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ You,Planeswalker.YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent").kind, CombatRestriction::PlayerMustAttack);
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ You"));
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ Player.Other"));
}

TEST(T8CombatStatics, CanAttackDefenderReadsAttackedYouTheirLastTurn)
{
    const char *line =
        "S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.attackedYouTheirLastTurn";
    EXPECT_TRUE(supported(line));
    EXPECT_TRUE(parsed(line).defenderAttackedYouLastTurn);
    EXPECT_FALSE(supported("S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.Other"));
}

TEST_F(CombatStaticsTest, PlayerMustAttackWantsAnAttackerOnTheControllerEvenAfterAttackingSomeoneElse)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(5); // declare attackers
    // Declared (so tapped) against the third player: the controller was not attacked, so the creature is reported.
    bear->setTapped(true);
    const auto result = issues({attack(bear, 0, 2)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("must attack if able"));
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(CombatStaticsTest, PlayerMustAttackIsReportedWithNoAttackersInTheDeclareStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(5);
    const auto result = issues({});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CombatStaticsTest, PlayerMustAttackSkipsADetainedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(5);
    ASSERT_EQ(issues({}).size(), 1);
    EndOfTurnBuff detain;
    detain.targetPlayerId = 0;
    detain.targetCardId = bear->getId();
    detain.detainedBy = 1;
    game->addEotBuffs({detain});
    EXPECT_TRUE(issues({}).isEmpty());
}

TEST_F(CombatStaticsTest, PlayerMustAttackDoesNotCountAnAttackOnTheControllersBattle)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    Server_Card *siege = put(players[1], "Test Siege");
    game->setActivePhase(5);
    bear->setTapped(true);
    CombatAttack onBattle = attack(bear, 0, 1);
    onBattle.defenderCardId = siege->getId();
    const auto result = issues({onBattle});
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("must attack if able"));
}

TEST_F(CombatStaticsTest, HasteAgainstOpponentsAndTheirPlaneswalkersDoesNotCoverABattle)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Brute");
    Server_Card *walker = put(players[1], "Test Walker");
    Server_Card *siege = put(players[1], "Test Siege");
    bear->setSummoningSick(true);
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    EXPECT_FALSE(sickIssue());
    ASSERT_EQ(declare(players[0], bear, 1, walker), Response::RespOk);
    EXPECT_FALSE(sickIssue());
    ASSERT_EQ(declare(players[0], bear, 1, siege), Response::RespOk);
    EXPECT_TRUE(sickIssue());
}

TEST_F(CombatStaticsTest, AttackedYouLastTurnCountsOnlyAnAttackOnThePlayer)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    Server_Card *walker = put(players[0], "Test Walker");
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[2], "Test Bear");
    wall->setSummoningSick(false);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);
    game->setActivePhase(5);
    first->setSummoningSick(false);
    ASSERT_EQ(declare(players[1], first, 0, walker), Response::RespOk); // only the planeswalker
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 2);
    game->setActivePhase(5);
    second->setSummoningSick(false);
    ASSERT_EQ(declare(players[2], second, 0), Response::RespOk); // the player
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(5);
    wall->setTapped(false);
    EXPECT_NE(declare(players[0], wall, 1), Response::RespOk);
    EXPECT_EQ(declare(players[0], wall, 2), Response::RespOk);
}

TEST_F(CombatStaticsTest, TappedCreaturesBlockUnderBlockTapped)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    attacker->setSummoningSick(false);
    Server_Card *blocker = put(players[1], "Test Bear");
    blocker->setTapped(true);
    attackAndAdvance(attacker);
    EXPECT_NE(block(players[1], blocker, attacker), Response::RespOk);
    put(players[1], "Test Usher");
    EXPECT_EQ(block(players[1], blocker, attacker), Response::RespOk);
}

TEST_F(CombatStaticsTest, BlockIfReachCoversOnlyTheNamedBlockerAgainstADragon)
{
    startGame();
    Server_Card *dragon = put(players[0], "Test Dragon");
    dragon->setSummoningSick(false);
    Server_Card *hunter = put(players[1], "Test Hunter");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance(dragon);
    EXPECT_NE(block(players[1], bear, dragon), Response::RespOk);
    EXPECT_EQ(block(players[1], hunter, dragon), Response::RespOk);
}

TEST_F(CombatStaticsTest, PlayerMustAttackIsReportedOnEnteringTheDeclareStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(4);
    game->setActivePhase(5);
    ASSERT_EQ(game->getCombat().getIssues().size(), 1);
    EXPECT_EQ(game->getCombat().getIssues()[0].cardId, bear->getId());
}

TEST_F(CombatStaticsTest, PlayerMustAttackSkipsASickCreatureHastyOnlyAgainstOthers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Trove");
    put(players[1], "Test Brute"); // haste against the Trove controller's opponents, not against that player
    bear->setSummoningSick(true);
    game->setActivePhase(5);
    bear->setTapped(true);
    EXPECT_TRUE(issues({attack(bear, 0, 2)}).isEmpty());
}

TEST_F(CombatStaticsTest, BarePlayerMustAttackCountsABattleAsSomewhereToAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Seeker");
    put(players[1], "Test Fence");
    put(players[2], "Test Fence");
    game->setActivePhase(5);
    EXPECT_TRUE(issues({}).isEmpty());
    put(players[1], "Test Siege");
    const auto result = issues({});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CombatStaticsTest, RedeclaringOntoThePlaneswalkerForgetsTheDirectAttack)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    Server_Card *walker = put(players[0], "Test Walker");
    Server_Card *bear = put(players[1], "Test Bear");
    wall->setSummoningSick(false);
    game->nextTurn();
    game->setActivePhase(5);
    bear->setSummoningSick(false);
    ASSERT_EQ(declare(players[1], bear, 0), Response::RespOk);
    ASSERT_EQ(declare(players[1], bear, 0, walker), Response::RespOk);
    game->nextTurn();
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(5);
    wall->setTapped(false);
    EXPECT_NE(declare(players[0], wall, 1), Response::RespOk);
}

TEST_F(CombatStaticsTest, HasteWithoutEnteringThisTurnStopsForANewArrival)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    lord->setSummoningSick(true);
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], lord, 1), Response::RespOk);
    EXPECT_TRUE(sickIssue());
    game->nextTurn();
    game->nextTurn();
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    lord->setSummoningSick(true); // as after a change of control
    lord->setTapped(false);
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], lord, 1), Response::RespOk);
    EXPECT_FALSE(sickIssue());
}

TEST_F(CombatStaticsTest, HasteFromAnAuraCoversOnlyTheEnchantedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *vigor = put(players[0], "Test Vigor");
    bear->setSummoningSick(true);
    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    EXPECT_TRUE(sickIssue());
    vigor->setParentCard(bear);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    EXPECT_FALSE(sickIssue());
}

TEST_F(CombatStaticsTest, MustAttackAdvisoryIsForgottenWhenCombatEndsWithoutAttackers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    put(players[1], "Test Trove");
    game->setActivePhase(4);
    game->setActivePhase(5);
    ASSERT_EQ(game->getCombat().getIssues().size(), 1);
    EXPECT_FALSE(game->getCombat().isActive()); // an advisory alone is not a combat
    game->setActivePhase(10);
    EXPECT_TRUE(game->getCombat().getIssues().isEmpty());
}
