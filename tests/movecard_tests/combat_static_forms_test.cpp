/** @file combat_static_forms_test.cpp
 *  @brief Combat statics: remaining CantAttack, CantBlock, MustAttack and attack-restriction forms.
 *         Uses made-up scripts only.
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
    {"thorn", "Name:Test Thorn\nManaCost:1 G\nTypes:Creature Elemental\nPT:2/2\n"
              "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"gatedthorn",
     "Name:Test Gated Thorn\nManaCost:1 G\nTypes:Creature Elemental\nPT:2/2\n"
     "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True | Condition$ Bogus\n"},
    // I5a: spells whose Effect names the targeted player's creatures through `RememberedPlayerCtrl`.
    {"hush", "Name:Test Hush\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Effect | ValidTgts$ Player | StaticAbilities$ NoAttack | RememberObjects$ Targeted\n"
             "SVar:NoAttack:Mode$ CantAttack | ValidCard$ Creature.RememberedPlayerCtrl | Description$ x\n"},
    {"gale", "Name:Test Gale\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ Effect | ValidTgts$ Player | StaticAbilities$ NoBlock | RememberObjects$ Targeted\n"
             "SVar:NoBlock:Mode$ CantBlock | ValidCard$ Creature.RememberedPlayerCtrl | Description$ x\n"},
    {"incite", "Name:Test Incite\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ Effect | ValidTgts$ Player | StaticAbilities$ Charge | RememberObjects$ Targeted\n"
               "SVar:Charge:Mode$ MustAttack | ValidCreature$ Creature.RememberedPlayerCtrl | Description$ x\n"},
    {"fury", "Name:Test Fury\nManaCost:3\nTypes:Creature Fury\nPT:3/3\n"
             "S:Mode$ MustAttack | ValidCreature$ Creature.Self | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Brute", "Test Hawk", "Test Edict", "Test Skyward", "Test Dread", "Test Hellbent", "Test Fury",
          "Test Hush", "Test Gale", "Test Incite", "Test Thorn", "Test Spider", "Test Gated Thorn"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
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
                                                                       {"Test Bear", "2/2"}};
                            if (pts.contains(name)) {
                                moved->setPT(pts.value(name));
                            }
                            if (qstrcmp(to, ZoneNames::TABLE) == 0) {
                                moved->setSummoningSick(false); // counts as having been there since the turn began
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

    /// Declares @p attacker at player 1, then blocks it with @p blocker and moves to the damage step.
    void blockedCombat(Server_Card *attacker, Server_Card *blocker)
    {
        game->setActivePhase(5);
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        Command_DeclareBlocker blockCmd;
        blockCmd.set_card_id(blocker->getId());
        blockCmd.set_attacker_player_id(0);
        blockCmd.set_attacker_card_id(attacker->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(blockCmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirmBlocks;
        confirmBlocks.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirmBlocks, rc, ges), Response::RespOk);
    }

    Response::ResponseCode dealDamage(GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        Command_DealCombatDamage cmd;
        return players[0]->cmdDealCombatDamage(cmd, rc, ges);
    }

    /// Answers the open question as @p player with the option whose key starts with @p prefix.
    Response::ResponseCode answer(int player, const QString &prefix)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespInternalError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).key.startsWith(prefix)) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[player]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Casts @p name (a sorcery that targets a player) from the stack as player 0 at @p target.
    bool castAtPlayer(const QString &name, int target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell) {
            return false;
        }
        Command_CreateArrow arrowCmd;
        arrowCmd.set_start_player_id(0);
        arrowCmd.set_start_zone(ZoneNames::STACK);
        arrowCmd.set_start_card_id(spell->getId());
        arrowCmd.set_target_player_id(target);
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        if (players[0]->cmdCreateArrow(arrowCmd, rc, arrowGes) != Response::RespOk) {
            return false;
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(spell->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(resolve, rc, ges) == Response::RespOk;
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

// I4: an optional "assign as though it weren't blocked" static asks the attacker's controller at damage.
TEST_F(CombatStaticFormsTest, OptionalAssignUnblockedSendsDamageToThePlayerWhenChosen)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    blockedCombat(thorn, spider);
    GameEventStorage ges;
    EXPECT_NE(dealDamage(ges), Response::RespOk); // asks first; nothing dealt
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 0);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(spider->getDamage(), 0);
    ASSERT_EQ(answer(0, "unblocked"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2);
    EXPECT_EQ(spider->getDamage(), 0);
    EXPECT_EQ(thorn->getDamage(), 1); // the blocker still deals its damage
    // One undo unit.
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(thorn->getDamage(), 0);
}

// G14: dealing damage again while its choice is open is answered Ok and leaves the choice (and the board) alone.
TEST_F(CombatStaticFormsTest, DealingAgainWhileTheDamageChoiceIsOpenIsOkAndKeepsTheChoice)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    blockedCombat(thorn, spider);
    GameEventStorage first;
    EXPECT_NE(dealDamage(first), Response::RespOk); // opens the question
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptId = game->getPendingResolve()->promptId;

    GameEventStorage again;
    EXPECT_EQ(dealDamage(again), Response::RespOk);
    for (const GameEventStorageItem *item : again.getGameEventList()) {
        const GameEvent &ev = item->getGameEvent();
        if (ev.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(ev.GetExtension(Event_GameLogNotice::ext).notice_type(), Event_GameLogNotice::COMBAT_REFUSED);
        }
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
    EXPECT_EQ(game->getCombat().getDamageStep(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    ASSERT_EQ(answer(0, "blocked"), Response::RespOk);
    EXPECT_EQ(spider->getDamage(), 2);
}

TEST_F(CombatStaticFormsTest, OptionalAssignUnblockedDeclinedKeepsTheBlockedDamage)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    blockedCombat(thorn, spider);
    GameEventStorage ges;
    EXPECT_NE(dealDamage(ges), Response::RespOk);
    ASSERT_EQ(answer(0, "blocked"), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(spider->getDamage(), 2);
}

TEST_F(CombatStaticFormsTest, OptionalAssignUnblockedIsNotAskedWhenUnblocked)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    game->setActivePhase(5);
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DeclareAttacker declare;
    declare.set_card_id(thorn->getId());
    declare.set_defender_player_id(1);
    declare.set_defender_card_id(-1);
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    Command_ConfirmCombat confirmBlocks;
    confirmBlocks.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirmBlocks, rc, ges), Response::RespOk);
    ASSERT_EQ(dealDamage(ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2);
}

TEST_F(CombatStaticFormsTest, OptionalAssignUnblockedWithAnUnsupportedConditionStaysManual)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Gated Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    blockedCombat(thorn, spider);
    GameEventStorage ges;
    ASSERT_EQ(dealDamage(ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(spider->getDamage(), 2);
}

// I5a: `RememberedPlayerCtrl` (the targeted player's creatures) in a combat static an Effect makes.
namespace
{
using StaticMap = QMap<QString, QString>;

QStringList effectReasons(const QString &link, const StaticMap &svars)
{
    return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(link), svars).reasons;
}

const QString kTargetedPlayer = "DB$ Effect | ValidTgts$ Player | StaticAbilities$ S | RememberObjects$ Targeted";
} // namespace

TEST(CombatStaticEffectForms, RememberedPlayerSelectorIsSupportedForEveryCombatMode)
{
    for (const char *line :
         {"Mode$ CantAttack | ValidCard$ Creature.RememberedPlayerCtrl",
          "Mode$ CantBlock | ValidCard$ Creature.RememberedPlayerCtrl",
          "Mode$ MustAttack | ValidCreature$ Creature.RememberedPlayerCtrl",
          "Mode$ CantAttack | ValidCard$ Creature.!RememberedPlayerCtrl",
          "Mode$ CantBlockBy | ValidAttacker$ Creature | ValidBlocker$ Creature.withoutFlying+RememberedPlayerCtrl"}) {
        EXPECT_TRUE(effectReasons(kTargetedPlayer, {{"S", line}}).isEmpty()) << line;
    }
}

TEST(CombatStaticEffectForms, RememberedPlayerNeedsAnEffectThatRemembersAPlayer)
{
    const QString line = "Mode$ CantAttack | ValidCard$ Creature.RememberedPlayerCtrl";
    EXPECT_TRUE(effectReasons("DB$ Effect | StaticAbilities$ S", {{"S", line}}).contains("static:remembered"));
    EXPECT_FALSE(effectReasons("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | StaticAbilities$ S",
                               {{"S", line}})
                     .isEmpty());
}

TEST(CombatStaticEffectForms, RememberedDefenderFilterIsReadAndOtherUnreadFormsStayManual)
{
    // Target$ naming the remembered player is read; a chosen-direction restriction stays manual.
    EXPECT_TRUE(effectReasons(kTargetedPlayer,
                              {{"S", "Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ Player.IsRemembered"}})
                    .isEmpty());
    EXPECT_FALSE(effectReasons("DB$ Effect | StaticAbilities$ S",
                               {{"S", "Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True"}})
                     .isEmpty());
    // A variable attack tax is read when the effect stamps the number it costs (`SetChosenNumber$`).
    EXPECT_TRUE(effectReasons("DB$ Effect | StaticAbilities$ S | SetChosenNumber$ X",
                              {{"S", "Mode$ CantAttackUnless | ValidCard$ Creature | Cost$ XChosen"},
                               {"X", "Count$xPaid"},
                               {"XChosen", "Count$ChosenNumber"}})
                    .isEmpty());
}

// Already supported before I5a (no change needed): a named attacker and the optional unblocked assignment.
TEST(CombatStaticEffectForms, NamedAttackerAndOptionalUnblockedAlreadyWork)
{
    EXPECT_TRUE(effectReasons("DB$ Effect | StaticAbilities$ S",
                              {{"S", "Mode$ CantBlockBy | ValidAttacker$ Creature.namedTest Name"}})
                    .isEmpty());
    EXPECT_TRUE(
        effectReasons("DB$ Effect | StaticAbilities$ S",
                      {{"S", "Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.EffectSource | Optional$ True"}})
            .isEmpty());
}

TEST_F(CombatStaticFormsTest, TargetedPlayersCreaturesCantAttackThisTurn)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_TRUE(castAtPlayer("Test Hush", 1));
    EXPECT_TRUE(issues({attack(mine, 0, 1)}).isEmpty());
    const auto bad = issues({attack(theirs, 1, 0)});
    ASSERT_EQ(bad.size(), 1);
    EXPECT_TRUE(bad[0].reason.contains("Test Bear can't attack because of Test Hush")) << bad[0].reason.toStdString();
    // One undo unit: the restriction goes with the resolution.
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(issues({attack(theirs, 1, 0)}).isEmpty());
}

TEST_F(CombatStaticFormsTest, TargetedPlayersCreaturesCantBlockThisTurn)
{
    startGame();
    Server_Card *brute = put(players[0], "Test Brute");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *third = put(players[2], "Test Bear");
    ASSERT_TRUE(castAtPlayer("Test Gale", 1));
    const auto bad = issues({attack(brute, 0, 1, {{1, theirs}})});
    ASSERT_EQ(bad.size(), 1);
    EXPECT_TRUE(bad[0].reason.contains("Test Bear can't block because of Test Gale")) << bad[0].reason.toStdString();
    EXPECT_TRUE(issues({attack(brute, 0, 2, {{2, third}})}).isEmpty());
}

TEST_F(CombatStaticFormsTest, TargetedPlayersCreaturesMustAttackThisTurn)
{
    startGame();
    Server_Card *home = put(players[1], "Test Bear");
    Server_Card *out = put(players[1], "Test Brute");
    home->setTapped(false);
    out->setTapped(false);
    put(players[0], "Test Bear"); // the caster's own creature is not named
    game->setActivePlayer(1);     // their turn: the creatures they control must attack
    ASSERT_TRUE(castAtPlayer("Test Incite", 1));
    const auto bad = issues({attack(out, 1, 0)});
    ASSERT_EQ(bad.size(), 1);
    EXPECT_TRUE(bad[0].reason.contains("Test Bear must attack if able because of Test Incite"))
        << bad[0].reason.toStdString();
    EXPECT_TRUE(issues({attack(out, 1, 0), attack(home, 1, 0)}).isEmpty());
}

} // namespace
