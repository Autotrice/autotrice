/** @file combat_selector_props_test.cpp
 *  @brief Tests for COMBAT-SELECTOR-PROPS: ValidSelector `blocked`, `blockingSource`, `blockedBySource` and
 *         `blockingTriggeredAttacker` read from the combat state; unknown references stay unknown.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatSelectorPropsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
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
        ResponseContainer rc(0);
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

    static Server_Card *put(Server_Player *player, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
        return to->getCards().last();
    }

    static QPair<int, int> key(const Server_Card *card)
    {
        return qMakePair(card->getZone()->getPlayer()->getPlayerId(), card->getId());
    }

    /// Declares @p attacker as attacking player 1, blocked by @p blockers.
    void attack(Server_Card *attacker, const QList<Server_Card *> &blockers)
    {
        attacker->setAttacking(true);
        CombatAttack a;
        a.attackerPlayerId = key(attacker).first;
        a.attackerCardId = attacker->getId();
        a.defenderPlayerId = 1;
        for (const Server_Card *b : blockers) {
            a.blockers.append(key(b));
        }
        a.blocked = !blockers.isEmpty();
        game->getCombat().setAttack(a);
    }

    rules::CardFacts relations(const Server_Card *card, const Server_Card *source, const Server_Card *trigger = nullptr)
    {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, card->getZone()->getPlayer() == players[0]);
        serverrules::fillCombatRelations(facts, card, source, trigger, game->getCombat());
        return facts;
    }

    static rules::Match test(const char *selector, const rules::CardFacts &facts)
    {
        return rules::ValidSelector::parse(selector, false, false, true).matches(facts);
    }
};

TEST_F(CombatSelectorPropsTest, PropertiesParse)
{
    for (const char *s : {"Creature.blocked", "Creature.blockingSource", "Creature.blockedBySource",
                          "Creature.blockingTriggeredAttacker"}) {
        const bool refs = QString(s) != "Creature.blocked";
        // blocked is filled by factsOf everywhere; the three references only where the board fills them.
        EXPECT_EQ(rules::ValidSelector::parse(s).unsupported.isEmpty(), !refs) << s;
        EXPECT_TRUE(rules::ValidSelector::parse(s, false, false, true).unsupported.isEmpty()) << s;
    }
    const rules::CardFacts none;
    EXPECT_EQ(test("Card.blocked", none), rules::Match::Unknown);
    EXPECT_EQ(test("Card.blockingSource", none), rules::Match::Unknown);
    EXPECT_EQ(test("Card.blockedBySource", none), rules::Match::Unknown);
    EXPECT_EQ(test("Card.blockingTriggeredAttacker", none), rules::Match::Unknown);
}

TEST(CombatSelectorRefusals, PathsThatCannotFillTheReferencesStayManual)
{
    using rules::ScriptAbility;
    const auto refused = [](const char *line) {
        return !rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr).isEmpty();
    };
    // J5c wired single-card targets of Destroy / DealDamage / Pump / Tap and DestroyAll (blocking_selector_test). A
    // Defined$ list and the other mass effects read facts the server doesn't fill. An AB's IsPresent$ gate is judged
    // on the activation board, which fills the source-relative combat relations, so it is supported.
    EXPECT_FALSE(refused("AB$ Destroy | Cost$ B B | ValidTgts$ Creature.blockingSource"));
    EXPECT_FALSE(refused("AB$ DealDamage | Cost$ T | ValidTgts$ Creature.blockedBySource | NumDmg$ 1"));
    EXPECT_FALSE(refused("SP$ DestroyAll | ValidCards$ Creature.blockingSource,Creature.blockedBySource"));
    EXPECT_FALSE(refused("SP$ TapAll | ValidCards$ Creature.blockingSource")); // Q1c
    EXPECT_FALSE(refused("AB$ Pump | Cost$ R | Defined$ Self | NumAtt$ +2 | IsPresent$ Creature.blockingSource"));
    EXPECT_TRUE(
        refused("DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | SacValid$ Creature.blockingTriggeredAttacker"));
    // blocked is filled by factsOf, so a target of it works.
    EXPECT_FALSE(refused("SP$ Destroy | ValidTgts$ Creature.blocked"));
}

TEST_F(CombatSelectorPropsTest, TwoBlockersOnTheSourceBothCountAndAnotherAttackersBlockerDoesNot)
{
    startGame();
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *other = put(players[0], ZoneNames::TABLE);
    Server_Card *b1 = put(players[1], ZoneNames::TABLE);
    Server_Card *b2 = put(players[1], ZoneNames::TABLE);
    Server_Card *b3 = put(players[1], ZoneNames::TABLE);
    attack(source, {b1, b2});
    attack(other, {b3});
    game->getCombat().setBlockersConfirmed(true);
    int n = 0;
    for (const Server_Card *c : {b1, b2, b3}) {
        n += test("Creature.blockingSource", relations(c, source)) == rules::Match::Yes ? 1 : 0;
    }
    EXPECT_EQ(n, 2);
    EXPECT_EQ(test("Creature.blockingSource", relations(b3, source)), rules::Match::No);
    EXPECT_EQ(test("Creature.blockingSource", relations(source, source)), rules::Match::No);
    EXPECT_EQ(test("Creature.blockedBySource", relations(source, source)), rules::Match::No);
}

TEST_F(CombatSelectorPropsTest, TheSourceBlockingMakesItsAttackerBlockedBySource)
{
    startGame();
    Server_Card *blocker = put(players[1], ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], ZoneNames::TABLE);
    Server_Card *other = put(players[0], ZoneNames::TABLE);
    attack(attacker, {blocker});
    attack(other, {});
    game->getCombat().setBlockersConfirmed(true);
    EXPECT_EQ(test("Creature.blockedBySource", relations(attacker, blocker)), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockedBySource", relations(other, blocker)), rules::Match::No);
    EXPECT_EQ(test("Creature.blockingSource", relations(attacker, blocker)), rules::Match::No);
}

TEST_F(CombatSelectorPropsTest, BlockedStaysTrueAfterTheBlockerLeaves)
{
    startGame();
    Server_Card *blocker = put(players[1], ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], ZoneNames::TABLE);
    Server_Card *free = put(players[0], ZoneNames::TABLE);
    attack(attacker, {blocker});
    attack(free, {});
    // Unconfirmed blocks are not settled.
    EXPECT_EQ(test("Creature.blocked", serverrules::factsOf(server.library, attacker, true)), rules::Match::Unknown);
    game->getCombat().setBlockersConfirmed(true);
    EXPECT_EQ(test("Creature.blocked", serverrules::factsOf(server.library, attacker, true)), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blocked", serverrules::factsOf(server.library, free, true)), rules::Match::No);
    EXPECT_EQ(test("Creature.blocked", serverrules::factsOf(server.library, blocker, false)), rules::Match::No);
    CombatAttack a = *game->getCombat().findAttack(key(attacker).first, attacker->getId());
    a.blockers.clear(); // the blocker left combat; the attacker stays blocked
    game->getCombat().setAttack(a);
    EXPECT_EQ(test("Creature.blocked", serverrules::factsOf(server.library, attacker, true)), rules::Match::Yes);
}

TEST_F(CombatSelectorPropsTest, NothingMatchesOutsideCombat)
{
    startGame();
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *other = put(players[1], ZoneNames::TABLE);
    for (const char *s : {"Creature.blocked", "Creature.blockingSource", "Creature.blockedBySource"}) {
        EXPECT_EQ(test(s, relations(other, source)), rules::Match::No) << s;
    }
}

TEST_F(CombatSelectorPropsTest, ASourceThatLeftTheBattlefieldIsUnknownNotZero)
{
    startGame();
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], ZoneNames::TABLE);
    attack(source, {blocker});
    game->getCombat().setBlockersConfirmed(true);
    EXPECT_EQ(test("Creature.blockingSource", relations(blocker, source)), rules::Match::Yes);
    Server_Card *dead = put(players[0], ZoneNames::GRAVE); // another card, now in a graveyard
    EXPECT_EQ(test("Creature.blockingSource", relations(blocker, dead)), rules::Match::Unknown);
    EXPECT_EQ(test("Creature.blockedBySource", relations(blocker, dead)), rules::Match::Unknown);
    EXPECT_EQ(test("Creature.blockingSource", relations(blocker, nullptr)), rules::Match::Unknown);
}

TEST_F(CombatSelectorPropsTest, TriggeredAttackerNeedsALiveAttackerInCombat)
{
    startGame();
    Server_Card *attacker = put(players[0], ZoneNames::TABLE);
    Server_Card *other = put(players[0], ZoneNames::TABLE);
    Server_Card *b1 = put(players[1], ZoneNames::TABLE);
    Server_Card *b2 = put(players[1], ZoneNames::TABLE);
    attack(attacker, {b1});
    attack(other, {b2});
    game->getCombat().setBlockersConfirmed(true);
    EXPECT_EQ(test("Creature.blockingTriggeredAttacker", relations(b1, nullptr, attacker)), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockingTriggeredAttacker", relations(b2, nullptr, attacker)), rules::Match::No);
    EXPECT_EQ(test("Creature.blockingTriggeredAttacker", relations(b1, nullptr, nullptr)), rules::Match::Unknown);
    Server_Card *idle = put(players[0], ZoneNames::TABLE); // on the battlefield but not attacking
    EXPECT_EQ(test("Creature.blockingTriggeredAttacker", relations(b1, nullptr, idle)), rules::Match::Unknown);
}

} // namespace
