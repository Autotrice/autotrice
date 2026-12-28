/** @file blocking_selector_test.cpp
 *  @brief W10-SELECTOR-BLOCKING: factsOf reports `blocking` from the combat state, so `Creature.blocking` selectors
 *         (ValidTgts$ / ValidCards$) answer Yes or No instead of Unknown. The fact is derived from CombatState on
 *         every call, so it adds no per-card state to serialize, undo or reconnect.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/trigger_self_state.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
// J5c: made-up sources whose abilities read the combat relation to the source.
const char *kReaper =
    "Name:Test Reaper\nManaCost:3 B\nTypes:Creature Reaper\nPT:3/3\n"
    "A:AB$ Destroy | Cost$ 0 | ValidTgts$ Creature.blockingSource | SpellDescription$ Kill a blocker.\n";
const char *kHunter = "Name:Test Hunter\nManaCost:3 R\nTypes:Creature Hunter\nPT:3/3\n"
                      "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Creature.blockedBySource | NumDmg$ 5 | "
                      "SpellDescription$ Hit the creature it blocks.\n";
const char *kSweeper = "Name:Test Sweeper\nManaCost:3 W\nTypes:Creature Sweeper\nPT:3/3\n"
                       "A:AB$ DestroyAll | Cost$ 0 | ValidCards$ Creature.blockingSource,Creature.blockedBySource\n";
const char *kMartyr = "Name:Test Martyr\nManaCost:B\nTypes:Creature Martyr\nPT:1/1\n"
                      "A:AB$ Destroy | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Giant", "Test Giant", "Test Bear", "Test Bear", "Test Reaper", "Test Hunter", "Test Sweeper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BlockingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("giant", kGiant);
        server.library.addScript("bear", kBear);
        server.library.addScript("reaper", kReaper);
        server.library.addScript("hunter", kHunter);
        server.library.addScript("sweeper", kSweeper);
        server.library.addScript("martyr", kMartyr);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    /// Moves the first card called @p name from zone @p from to zone @p to and returns it (by position in a library).
    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        Server_CardZone *source = zone(player, from);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove cardToMove;
                cardToMove.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&cardToMove}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    rules::CardFacts factsOfCard(Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, card->getZone()->getPlayer() == players[0]);
    }

    bool matches(const char *selector, Server_Card *card) const
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(QString::fromLatin1(selector));
        EXPECT_TRUE(parsed.isSupported()) << selector;
        return parsed.matches(serverrules::factsOf(server.library, card, true)) == rules::Match::Yes;
    }
};

TEST_F(BlockingTest, ABlockerOfALiveAttackMatchesBlockingAndTheAttackerDoesNot)
{
    startGame();
    Server_Card *attacker = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bystander = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(attacker && blocker && bystander);
    EXPECT_TRUE(factsOfCard(blocker).blockingKnown);
    EXPECT_FALSE(matches("Creature.blocking", blocker)); // no combat yet
    CombatAttack attack;
    attack.attackerPlayerId = players[0]->getPlayerId();
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = players[1]->getPlayerId();
    attack.blockers.append({players[1]->getPlayerId(), blocker->getId()});
    attack.blocked = true;
    game->getCombat().setAttacks({attack});
    EXPECT_FALSE(matches("Creature.blocking", blocker)); // blocks still being chosen (CR 509.1)
    game->getCombat().setBlockersConfirmed(true);
    EXPECT_TRUE(matches("Creature.blocking", blocker));
    EXPECT_TRUE(matches("Creature.blocking+YouCtrl", blocker));
    EXPECT_FALSE(matches("Creature.blocking", bystander));
    EXPECT_FALSE(matches("Creature.blocking", attacker));
    // The combat ends: nothing blocks any more.
    game->getCombat().setAttacks({});
    EXPECT_FALSE(matches("Creature.blocking", blocker));
}

TEST_F(BlockingTest, ARealAttackingOrBlockingSelectorIsKnownNotUnknown)
{
    startGame();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    const rules::ValidSelector parsed =
        rules::ValidSelector::parse(QStringLiteral("Creature.attacking,Creature.blocking"));
    ASSERT_TRUE(parsed.isSupported());
    EXPECT_EQ(parsed.matches(serverrules::factsOf(server.library, giant, true)), rules::Match::No);
}

/// Puts @p attacker (player 0) in combat, blocked by @p blocker (player 1) when non-null; blocks are settled.
static void setCombat(Server_Game *game, Server_Card *attacker, Server_Card *blocker, bool settled = true)
{
    CombatAttack attack;
    attack.attackerPlayerId = attacker->getZone()->getPlayer()->getPlayerId();
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = 1 - attack.attackerPlayerId;
    if (blocker) {
        attack.blockers.append({blocker->getZone()->getPlayer()->getPlayerId(), blocker->getId()});
        attack.blocked = true;
    }
    attacker->setAttacking(true);
    game->getCombat().setAttacks({attack});
    game->getCombat().setBlockersConfirmed(settled);
}

/// Activates ability 0 of @p source, optionally aims it at @p target, and resolves it. Returns the resolve response.
static Response::ResponseCode runAbility(Server_Player *player, Server_Card *source, Server_Card *target, bool *aimed)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(source->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto activated = player->cmdActivateAbility(cmd, rc, ges);
    if (activated != Response::RespOk) {
        return activated;
    }
    const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
    if (stack.isEmpty()) {
        return Response::RespContextError;
    }
    Server_Card *token = stack.last();
    if (target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(player->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(token->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        GameEventStorage arrowEvents;
        const auto made = player->cmdCreateArrow(arrow, rc, arrowEvents);
        if (aimed) {
            *aimed = made == Response::RespOk;
        }
    }
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    GameEventStorage done;
    return player->cmdResolveCard(resolveCmd, rc, done);
}

static bool onTable(Server_Player *p, const Server_Card *card)
{
    return p->getZones().value(ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
}

TEST(BlockingSourceSupport, TargetsAndDestroyAllOfTheSourcesBlockersAreAutomated)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line), false, nullptr); };
    EXPECT_TRUE(reasons("AB$ Destroy | Cost$ B B | ValidTgts$ Creature.blockingSource").isEmpty());
    EXPECT_TRUE(reasons("AB$ Destroy | Cost$ B B | ValidTgts$ Creature.Green+blockingSource").isEmpty());
    EXPECT_TRUE(reasons("AB$ DealDamage | Cost$ T | ValidTgts$ Creature.blockedBySource | NumDmg$ 1").isEmpty());
    EXPECT_TRUE(reasons("AB$ Tap | Cost$ 1 W | ValidTgts$ Creature.blockingSource").isEmpty());
    EXPECT_TRUE(reasons("AB$ Pump | Cost$ B | ValidTgts$ Creature.blockingSource | NumAtt$ -1 | NumDef$ -1").isEmpty());
    EXPECT_TRUE(reasons("SP$ DestroyAll | ValidCards$ Creature.blockingSource,Creature.blockedBySource").isEmpty());
    // The source sacrifices itself to pay: the ability token carries the source's block relations, so the target
    // is still readable (COMBAT-SAC-SOURCE).
    EXPECT_TRUE(reasons("AB$ Destroy | Cost$ B Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource").isEmpty());
    // An activation gate on the source's blockers: the activation command measures it on a board that carries the
    // source's combat relations (automated by #1906; the combat IsPresent parse is #1701).
    EXPECT_TRUE(
        reasons("AB$ Pump | Cost$ R | Defined$ Self | NumAtt$ +2 | IsPresent$ Creature.blockingSource").isEmpty());
    // Q1c: the group APIs that fill combat relations now accept them (a source that sacrifices itself still refuses).
    EXPECT_TRUE(reasons("DB$ TapAll | ValidCards$ Creature.blockingSource").isEmpty());
    EXPECT_TRUE(reasons("SP$ PumpAll | ValidCards$ Creature.blockedBySource | NumAtt$ -1").isEmpty());
    EXPECT_FALSE(reasons("AB$ TapAll | Cost$ Sac<1/CARDNAME> | ValidCards$ Creature.blockingSource").isEmpty());
    // A reference with no source to read stays unsupported on every other parse.
    EXPECT_FALSE(rules::TargetSpec::parse("Creature.blockingSource").isSupported());
    EXPECT_TRUE(rules::TargetSpec::parse("Creature.blockingSource", false, true).isSupported());
}

TEST_F(BlockingTest, ADestroyTargetMustBeBlockingTheSource)
{
    startGame();
    Server_Card *reaper = move(players[0], "Test Reaper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bystander = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(reaper && blocker && bystander);
    setCombat(game, reaper, blocker);
    // A creature that is not blocking the source is not a legal target: nothing is destroyed.
    runAbility(players[0], reaper, bystander, nullptr);
    EXPECT_TRUE(onTable(players[1], bystander));
    EXPECT_TRUE(onTable(players[1], blocker));
}

TEST_F(BlockingTest, ADestroyTargetThatBlocksTheSourceDiesAndUndoes)
{
    startGame();
    Server_Card *reaper = move(players[0], "Test Reaper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(reaper && blocker);
    setCombat(game, reaper, blocker);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[0], reaper, blocker, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_FALSE(onTable(players[1], blocker));
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], blocker));
}

TEST_F(BlockingTest, UnsettledBlocksLeaveTheTargetUnknownSoNothingHappens)
{
    startGame();
    Server_Card *reaper = move(players[0], "Test Reaper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(reaper && blocker);
    setCombat(game, reaper, blocker, /*settled=*/false);
    runAbility(players[0], reaper, blocker, nullptr);
    EXPECT_TRUE(onTable(players[1], blocker));
}

TEST_F(BlockingTest, BlockedBySourceTargetsTheCreatureTheSourceBlocks)
{
    startGame();
    Server_Card *hunter = move(players[1], "Test Hunter", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *attacker = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *other = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(hunter && attacker && other);
    setCombat(game, attacker, hunter);              // the hunter (the source) blocks the attacker
    runAbility(players[1], hunter, other, nullptr); // not blocked by the hunter: refused, nothing changes
    EXPECT_TRUE(onTable(players[0], other));
    bool aimed = false;
    ASSERT_EQ(runAbility(players[1], hunter, attacker, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_FALSE(onTable(players[0], attacker)); // 5 damage kills the 3/3 it blocks
}

TEST_F(BlockingTest, DestroyAllTakesOnlyTheSourcesBlockersAndUndoes)
{
    startGame();
    Server_Card *sweeper = move(players[0], "Test Sweeper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bystander = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *mine = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(sweeper && blocker && bystander && mine);
    setCombat(game, sweeper, blocker);
    ASSERT_EQ(runAbility(players[0], sweeper, nullptr, nullptr), Response::RespOk);
    EXPECT_FALSE(onTable(players[1], blocker));
    EXPECT_TRUE(onTable(players[1], bystander));
    EXPECT_TRUE(onTable(players[0], sweeper));
    EXPECT_TRUE(onTable(players[0], mine));
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], blocker));
}

TEST_F(BlockingTest, DestroyAllWithUnsettledBlocksDestroysNothing)
{
    startGame();
    Server_Card *sweeper = move(players[0], "Test Sweeper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(sweeper && blocker);
    setCombat(game, sweeper, blocker, /*settled=*/false);
    runAbility(players[0], sweeper, nullptr, nullptr);
    EXPECT_TRUE(onTable(players[1], blocker));
    EXPECT_TRUE(onTable(players[0], sweeper));
}

} // namespace
