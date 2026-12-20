/** @file activation_phases_rest_test.cpp
 *  @brief H4c: ActivationPhases (55 cards): H4c: ActivationPhases (55 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"ambush", "Name:Test Ambush\nManaCost:no cost\nTypes:Instant\n"
               "A:SP$ GainLife | LifeAmount$ 2 | ActivationPhases$ Declare Attackers\n"},
    {"rush", "Name:Test Rush\nManaCost:no cost\nTypes:Instant\n"
             "A:SP$ GainLife | LifeAmount$ 2 | ActivationPhases$ Upkeep->Declare Blockers | "
             "ActivationFirstCombat$ True\n"},
    {"trap", "Name:Test Trap\nManaCost:no cost\nTypes:Instant\n"
             "A:SP$ GainLife | LifeAmount$ 2 | ActivationAfterBlockers$ True\n"},
    {"trapMain2", "Name:Test Trap Main2\nManaCost:no cost\nTypes:Instant\n"
                  "A:SP$ GainLife | LifeAmount$ 2 | ActivationPhases$ Declare Blockers->Main2 | "
                  "ActivationAfterBlockers$ True\n"},
    {"sorcery", "Name:Test Slow\nManaCost:no cost\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 2 | ActivationPhases$ Main2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Ambush", "Test Rush", "Test Slow", "Test Trap", "Test Trap Main2"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ActivationPhasesRestTest : public ::testing::Test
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
};

rules::FaceSupport supportOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Instant\n") + lines);
    return rules::checkSupport(script.faces.first());
}

TEST(ActivationPhasesSpellSupport, ReadableSpellPhasesAreAutomated)
{
    for (const char *line :
         {"A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ Declare Attackers",
          "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | ActivationPhases$ Upkeep->Declare Blockers | "
          "ActivationFirstCombat$ True",
          "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
          "ActivationPhases$ BeginCombat->EndCombat",
          "A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ BeginCombat->Combat Damage",
          "A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ Main2,End of Turn",
          // Forge's Cleanup follows the end step; the server has no separate phase for it, so it maps to the end step.
          "A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ Main2->Cleanup",
          "A:SP$ Effect | StaticAbilities$ STCant | ActivationPhases$ Declare Attackers\n"
          "SVar:STCant:Mode$ CantAttack | ValidCard$ Creature | Description$ x"}) {
        const auto s = supportOf(QString::fromLatin1(line) + QLatin1Char('\n'));
        ASSERT_FALSE(s.abilities.isEmpty()) << line;
        EXPECT_TRUE(s.abilities[0].supported) << line << ": " << s.abilities[0].reasons.join(", ").toStdString();
    }
}

TEST(ActivationPhasesSpellSupport, UnreadableFormsStayManual)
{
    for (const char *line : {"A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ Main2->Upkeep",
                             "A:SP$ GainLife | LifeAmount$ 1 | ActivationPhases$ Sometime",
                             "A:SP$ GainLife | LifeAmount$ 1 | ActivationFirstCombat$ True",
                             "A:SP$ GainLife | LifeAmount$ 1 | Boast$ True | ActivationPhases$ Upkeep",
                             "A:SP$ GainLife | LifeAmount$ 1 | GameActivationLimit$ 1 | ActivationPhases$ Upkeep",
                             "A:SP$ GainLife | LifeAmount$ 1 | OpponentTurn$ True | ActivationPhases$ Upkeep"}) {
        const auto s = supportOf(QString::fromLatin1(line) + QLatin1Char('\n'));
        ASSERT_FALSE(s.abilities.isEmpty()) << line;
        EXPECT_FALSE(s.abilities[0].supported) << line;
    }
    // A chained link is never activated or cast, so an activation key on it means nothing.
    const auto link =
        rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | LifeAmount$ 1 | ActivationPhases$ Upkeep"));
    EXPECT_TRUE(rules::checkAbilityLink(link).isEmpty()) << rules::checkAbilityLink(link).join(", ").toStdString();
}

TEST_F(ActivationPhasesRestTest, SpellIsRefusedOutsideItsPhasesAtThePayStep)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *ambush = put(p, "Test Ambush", ZoneNames::STACK);
    ASSERT_NE(ambush, nullptr);
    for (int phase : {1, 3, 4, 6, 9}) {
        game->setActivePhase(phase);
        EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), ambush).isEmpty()) << phase;
    }
    Command_PayCost pay;
    pay.set_card_id(ambush->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    game->setActivePhase(3);
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError); // refused; nothing paid
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
    game->setActivePhase(5); // declare attackers: allowed, on any player's turn
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), ambush).isEmpty());
    GameEventStorage ges2;
    EXPECT_NE(p->cmdPayCost(pay, rc, ges2), Response::RespContextError);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(5);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), ambush).isEmpty());
}

TEST_F(ActivationPhasesRestTest, SorcerySpellStillNeedsItsMainPhaseAndItsListedPhase)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *slow = put(p, "Test Slow", ZoneNames::STACK);
    ASSERT_NE(slow, nullptr);
    game->setActivePhase(3); // a main phase, but not the listed one
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), slow).isEmpty());
    game->setActivePhase(9);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), slow).isEmpty());
}

TEST_F(ActivationPhasesRestTest, FirstCombatOnlyBlocksAfterAnEarlierAttack)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *rush = put(p, "Test Rush", ZoneNames::STACK);
    ASSERT_NE(rush, nullptr);
    game->setActivePhase(4);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), rush).isEmpty());
    game->setActivePhase(8); // end of combat is outside Upkeep->Declare Blockers
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), rush).isEmpty());
}

TEST_F(ActivationPhasesRestTest, FirstCombatRefusesOnceASecondCombatBeginsEvenWithNoAttackers)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *rush = put(p, "Test Rush", ZoneNames::STACK);
    ASSERT_NE(rush, nullptr);
    game->setActivePhase(4); // first combat, nobody attacks
    game->setActivePhase(5);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), rush).isEmpty());
    game->setActivePhase(8);
    game->setActivePhase(9);
    game->setActivePhase(4); // an extra combat begins
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), rush).isEmpty());
    game->setActivePhase(5);
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), rush).isEmpty());
    EXPECT_EQ(game->getTurnHistory()->combatsBegun, 2);
}

TEST_F(ActivationPhasesRestTest, AutomationOffNeverRefuses)
{
    startGame(false, false);
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *ambush = put(p, "Test Ambush", ZoneNames::STACK);
    ASSERT_NE(ambush, nullptr);
    game->setActivePhase(3);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), ambush).isEmpty());
}

TEST_F(ActivationPhasesRestTest, AfterBlockersNeedsTheBlocksLockedFromDeclareBlockersToEndOfCombat)
{
    // #1910: "only during combat after blockers are declared". With no attackers the declare blockers step is skipped
    // (CR 508.8), and priority comes only once the blocks are declared (CR 509), so neither that step before the
    // blocks are locked, nor main phase 2 or the end step, counts.
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *trap = put(p, "Test Trap", ZoneNames::STACK);
    ASSERT_NE(trap, nullptr);
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    auto refused = [&] {
        return !serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), trap).isEmpty();
    };
    for (int phase : {3, 5, 6, 7, 8, 9, 10}) {
        game->setActivePhase(phase);
        EXPECT_TRUE(refused()) << "no combat, phase " << phase;
    }

    CombatAttack attack;
    attack.attackerPlayerId = p->getPlayerId();
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = players[1]->getPlayerId();
    // Another player's combat counts too: the trap is cast on players[1]'s turn.
    game->setActivePlayer(players[1]->getPlayerId());
    CombatState &combat = game->getCombat();
    combat.setAttacks({attack});
    combat.setAttackersConfirmed(true);
    game->setActivePhase(6);
    EXPECT_TRUE(refused()) << "blocks are still being chosen";

    combat.setBlockersConfirmed(true);
    for (int phase : {6, 7, 8}) {
        game->setActivePhase(phase);
        EXPECT_FALSE(refused()) << phase;
    }
    // Every attacker left combat after the blocks: the rest of combat is still after blockers were declared.
    combat.setAttacks({});
    game->setActivePhase(7);
    EXPECT_FALSE(refused());

    // A combat played by hand (an attacking flag, no declared attack on record) can't be judged: let through.
    (void)combat.clear();
    bear->setAttacking(true);
    game->setActivePhase(6);
    EXPECT_FALSE(refused());
    // Leaving the combat steps clears that flag too, so a later step into combat with no attack is refused.
    game->setActivePhase(9);
    EXPECT_FALSE(bear->getAttacking());
    game->setActivePhase(6);
    EXPECT_TRUE(refused());
}

TEST_F(ActivationPhasesRestTest, AfterBlockersIsNotImpliedByAPhaseListReachingMain2)
{
    // #1910: a phase list whose every phase is the declare blockers step or later used to imply the restriction, so
    // the card was allowed in main phase 2 of a turn with no combat. The gate now reads the combat itself.
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *trap = put(p, "Test Trap Main2", ZoneNames::STACK);
    ASSERT_NE(trap, nullptr);
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    auto refused = [&] {
        return !serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), trap).isEmpty();
    };
    for (int phase : {6, 7, 8, 9}) {
        game->setActivePhase(phase);
        EXPECT_TRUE(refused()) << "no combat, phase " << phase;
    }

    CombatAttack attack;
    attack.attackerPlayerId = p->getPlayerId();
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = players[1]->getPlayerId();
    CombatState &combat = game->getCombat();
    combat.setAttacks({attack});
    combat.setAttackersConfirmed(true);
    combat.setBlockersConfirmed(true);
    game->setActivePhase(7);
    EXPECT_FALSE(refused());

    // Main phase 2 stays closed even with the blocks locked: the restriction is combat-only, not just "a combat
    // happened". Moving there forgets the combat, so it is set up again to show that it would not help.
    game->setActivePhase(9);
    combat.setAttacks({attack});
    combat.setAttackersConfirmed(true);
    combat.setBlockersConfirmed(true);
    EXPECT_TRUE(refused()) << "main phase 2 is past the end of combat";
}

} // namespace
