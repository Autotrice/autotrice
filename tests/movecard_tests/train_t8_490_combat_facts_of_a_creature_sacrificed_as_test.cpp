/** @file train_t8_490_combat_facts_of_a_creature_sacrificed_as_test.cpp
 *  @brief COMBAT-SAC-SOURCE: an activated ability whose cost sacrifices its source still reads the source's block
 *         relations. They are copied onto the ability token before the cost is paid, so the target check (arrow
 *         draw, valid-target list) and the resolve answer `blockingSource` / `blockedBySourceLKI` like a live
 *         combat entry. Tinder Wall, Urborg Panther and Wall of Corpses read these forms. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

// CostPayer::pay has a frame of over 1 MB in an unoptimized MSVC build, more than the default 1 MB stack:
// reserve room for it so this test runs in Debug as well as Release (as t8_469 does).
#if defined(_MSC_VER)
#pragma comment(linker, "/STACK:8388608")
#endif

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
// Made-up sources whose abilities read the relation to a source that sacrifices itself as the cost:
// Tinder Wall / Wall of Corpses use `blockedBySourceLKI`, Urborg Panther `blockingSource`.
const char *kMartyr =
    "Name:Test Martyr\nManaCost:B\nTypes:Creature Martyr\nPT:1/1\n"
    "A:AB$ Destroy | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource | "
    "SpellDescription$ Destroy target creature blocking it.\n";
const char *kHunter = "Name:Test Hunter\nManaCost:3 R\nTypes:Creature Hunter\nPT:3/3\n"
                      "A:AB$ DealDamage | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.blockedBySourceLKI | NumDmg$ 5 | "
                      "SpellDescription$ Hit the creature it blocks.\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Giant", "Test Giant", "Test Bear", "Test Bear", "Test Martyr", "Test Hunter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatSacSourceTest : public ::testing::Test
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
        server.library.addScript("martyr", kMartyr);
        server.library.addScript("hunter", kHunter);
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

    /// Moves the first card called @p name from zone @p from to zone @p to and returns it.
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
};

/// Puts @p attacker (player 0) in combat, blocked by @p blocker (player 1) when non-null; blocks settled by default.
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

/// Activates ability 0 of @p source with its cost paid, optionally aims it at @p target and resolves it.
static Response::ResponseCode runAbility(Server_Player *player, Server_Card *source, Server_Card *target, bool *aimed)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(source->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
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

// The parser: an activated ability that sacrifices its source reads the source-relative forms now that the ability
// token carries them. A group API with the same cost still has no snapshot, and a non-activated line keeps the
// refusal.
TEST(CombatSacSourceSupport, ActivatedTargetsAreReadBeforeTheSourceIsSacrificed)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line), false, nullptr); };
    EXPECT_TRUE(reasons("AB$ Destroy | Cost$ B Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource").isEmpty());
    EXPECT_TRUE(
        reasons("AB$ DealDamage | Cost$ R Sac<1/CARDNAME> | ValidTgts$ Creature.blockedBySourceLKI | NumDmg$ 2")
            .isEmpty());
    EXPECT_FALSE(reasons("AB$ TapAll | Cost$ Sac<1/CARDNAME> | ValidCards$ Creature.blockingSource").isEmpty());
    EXPECT_FALSE(reasons("SP$ DealDamage | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource").isEmpty());
}

// The source attacks, is blocked, then sacrifices itself: the blocker is still the target and is destroyed.
TEST_F(CombatSacSourceTest, SacrificingTheAttackerKeepsItsBlockerAsATarget)
{
    startGame();
    Server_Card *martyr = move(players[0], "Test Martyr", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bystander = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(martyr && blocker && bystander);
    setCombat(game, martyr, blocker);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[0], martyr, blocker, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_FALSE(onTable(players[1], blocker));
    EXPECT_TRUE(onTable(players[1], bystander));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(martyr->getId()), martyr) << "the cost was paid";
}

// The source blocks, then sacrifices itself: the attacker it blocks is still the target and takes the damage.
TEST_F(CombatSacSourceTest, SacrificingTheBlockerKeepsTheAttackerItBlocksAsATarget)
{
    startGame();
    Server_Card *attacker = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *hunter = move(players[1], "Test Hunter", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(attacker && hunter);
    setCombat(game, attacker, hunter);
    bool aimed = false;
    ASSERT_EQ(runAbility(players[1], hunter, attacker, &aimed), Response::RespOk);
    EXPECT_TRUE(aimed);
    EXPECT_FALSE(onTable(players[0], attacker)) << "5 damage kills the 3/3 it blocked";
}

// The pairs name cards by player and id, so a card that left the battlefield and came back is a new object: it did
// not block the source, even though its id is the one in the copied pair.
TEST_F(CombatSacSourceTest, ACardThatLeftAndCameBackIsNotTheOneThatBlocked)
{
    startGame();
    Server_Card *martyr = move(players[0], "Test Martyr", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(martyr && blocker);
    setCombat(game, martyr, blocker);
    Command_ActivateAbility cmd;
    cmd.set_card_id(martyr->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    // The same card, a new object.
    move(players[1], "Test Bear", ZoneNames::TABLE, ZoneNames::HAND);
    Server_Card *returned = move(players[1], "Test Bear", ZoneNames::HAND, ZoneNames::TABLE);
    ASSERT_TRUE(returned);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(returned->getId());
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    GameEventStorage done;
    players[0]->cmdResolveCard(resolveCmd, rc, done);
    EXPECT_TRUE(onTable(players[1], returned));
}

// The target is removed before the resolve: the arrow is dropped, nothing else is destroyed.
TEST_F(CombatSacSourceTest, ATargetRemovedBeforeResolveChangesNothing)
{
    startGame();
    Server_Card *martyr = move(players[0], "Test Martyr", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bystander = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(martyr && blocker && bystander);
    setCombat(game, martyr, blocker);
    Command_ActivateAbility cmd;
    cmd.set_card_id(martyr->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(blocker->getId());
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    move(players[1], "Test Bear", ZoneNames::TABLE, ZoneNames::GRAVE);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    GameEventStorage done;
    players[0]->cmdResolveCard(resolveCmd, rc, done);
    EXPECT_TRUE(onTable(players[1], bystander));
}

// Unsettled blocks are not copied (nothing is settled yet), so the target stays unknown and nothing is destroyed.
TEST_F(CombatSacSourceTest, UnsettledBlocksLeaveTheTargetUnknown)
{
    startGame();
    Server_Card *martyr = move(players[0], "Test Martyr", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(martyr && blocker);
    setCombat(game, martyr, blocker, /*settled=*/false);
    runAbility(players[0], martyr, blocker, nullptr);
    EXPECT_TRUE(onTable(players[1], blocker));
}

// Undoing the payment restores the source and leaves the ability on the stack, as for any other cost.
TEST_F(CombatSacSourceTest, UndoingThePaymentRestoresTheSource)
{
    startGame();
    Server_Card *martyr = move(players[0], "Test Martyr", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(martyr && blocker);
    setCombat(game, martyr, blocker);
    Command_ActivateAbility cmd;
    cmd.set_card_id(martyr->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const int stackSize = zone(players[0], ZoneNames::STACK)->getCards().size();
    EXPECT_FALSE(onTable(players[0], martyr)) << "sacrificed";
    Command_UndoMana undo;
    GameEventStorage undoEvents;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, undoEvents), Response::RespOk);
    EXPECT_TRUE(onTable(players[0], martyr)) << "the payment is undone";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(martyr->getId()), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), stackSize) << "the ability stays on the stack";
}

} // namespace
