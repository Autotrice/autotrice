/** @file valid_combat_zone_test.cpp
 *  @brief Q1c: source-relative combat and zone qualifiers in selectors (43 cards): Q1c: source-relative combat and zone
 * qualifiers in selectors (43 cards) Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"giant", "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n"},
    // Q1c: made-up sources whose group abilities read the combat relation to the source.
    {"warden", "Name:Test Warden\nManaCost:3 W\nTypes:Creature Warden\nPT:3/3\n"
               "A:AB$ TapAll | Cost$ 0 | ValidCards$ Creature.blockingSource | SpellDescription$ Tap blockers.\n"},
    {"hexer", "Name:Test Hexer\nManaCost:3 R\nTypes:Creature Hexer\nPT:3/3\n"
              "A:AB$ DamageAll | Cost$ 0 | ValidCards$ Creature.blockedBySource | NumDmg$ 5 | "
              "SpellDescription$ Hit what it blocks.\n"},
    {"marker", "Name:Test Marker\nManaCost:3 U\nTypes:Creature Marker\nPT:3/3\n"
               "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.blockingSource | CounterType$ P1P1 | "
               "CounterNum$ 1 | SpellDescription$ Counter each blocker.\n"},
    {"martyr", "Name:Test Martyr\nManaCost:B\nTypes:Creature Martyr\nPT:1/1\n"
               "A:AB$ TapAll | Cost$ Sac<1/CARDNAME> | ValidCards$ Creature.blockingSource\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden", "Test Hexer", "Test Marker", "Test Martyr", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidCombatZoneTest : public ::testing::Test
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

/// Puts @p attacker in combat, blocked by @p blocker when non-null; @p settled says the blocks are confirmed.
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

/// Activates ability 0 of @p source and resolves it; returns the activation response (RespOk when it resolved).
static Response::ResponseCode runAbility(Server_Player *player, Server_Card *source)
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
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(stack.last()->getId());
    GameEventStorage resolveEvents;
    return player->cmdResolveCard(resolveCmd, rc, resolveEvents);
}

TEST_F(ValidCombatZoneTest, TapAllTakesOnlyTheSourcesBlockersAndUndoes)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_TRUE(warden && blocker && bystander);
    setCombat(game, warden, blocker);
    ASSERT_EQ(runAbility(players[0], warden), Response::RespOk);
    EXPECT_TRUE(blocker->getTapped());
    EXPECT_FALSE(bystander->getTapped());
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_FALSE(blocker->getTapped());
}

TEST_F(ValidCombatZoneTest, TapAllWithUnsettledBlocksChangesNothing)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_TRUE(warden && blocker);
    setCombat(game, warden, blocker, /*settled=*/false);
    runAbility(players[0], warden);
    EXPECT_FALSE(blocker->getTapped());
}

TEST_F(ValidCombatZoneTest, DamageAllHitsWhatTheSourceBlocksOnly)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer");
    Server_Card *attacker = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_TRUE(hexer && attacker && bystander);
    // The hexer blocks the attacker.
    CombatAttack attack;
    attack.attackerPlayerId = players[1]->getPlayerId();
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = players[0]->getPlayerId();
    attack.blockers.append({players[0]->getPlayerId(), hexer->getId()});
    attack.blocked = true;
    attacker->setAttacking(true);
    game->getCombat().setAttacks({attack});
    game->getCombat().setBlockersConfirmed(true);
    ASSERT_EQ(runAbility(players[0], hexer), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCards().indexOf(bystander), -1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().indexOf(attacker), -1); // 5 damage kills a 2/2
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCards().indexOf(attacker), -1);
}

TEST_F(ValidCombatZoneTest, PutCounterAllMarksTheSourcesBlockers)
{
    startGame();
    Server_Card *marker = put(players[0], "Test Marker");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_TRUE(marker && blocker && bystander);
    setCombat(game, marker, blocker);
    ASSERT_EQ(runAbility(players[0], marker), Response::RespOk);
    EXPECT_GT(blocker->getCounters().size(), 0);
    EXPECT_EQ(bystander->getCounters().size(), 0);
}

TEST_F(ValidCombatZoneTest, SacrificedSourceStaysManual)
{
    startGame();
    using rules::ScriptAbility;
    EXPECT_FALSE(rules::checkAbilityLink(
                     ScriptAbility::parse("AB$ TapAll | Cost$ Sac<1/CARDNAME> | ValidCards$ Creature.blockingSource"),
                     false, nullptr)
                     .isEmpty());
}

TEST_F(ValidCombatZoneTest, RememberedCombatFactsAndZoneFacts)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Giant");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    ASSERT_TRUE(attacker && blocker && other);
    setCombat(game, attacker, blocker);
    const QList<Server_Card *> remembered = {attacker};
    auto filled = [&](Server_Card *card, const QList<Server_Card *> &rem) {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        serverrules::fillCombatRelations(facts, card, nullptr, nullptr, game->getCombat(), nullptr, &rem);
        return facts;
    };
    auto test = [&](const char *selector, const rules::CardFacts &facts) {
        return rules::ValidSelector::parse(QString::fromLatin1(selector), false, false, true).matches(facts);
    };
    // The blocker blocks the remembered attacker; the attacker was blocked by the remembered blocker.
    EXPECT_EQ(test("Creature.blockingRemembered", filled(blocker, remembered)), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockedRemembered", filled(blocker, remembered)), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockingRemembered", filled(other, remembered)), rules::Match::No);
    EXPECT_EQ(test("Creature.blockedByRemembered", filled(attacker, {blocker})), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockedByRemembered", filled(other, {blocker})), rules::Match::No);
    // blockedThisTurn reads the turn history's block record (none here), so outside combat it is No, not unknown.
    EXPECT_EQ(test("Creature.blockedThisTurn", filled(blocker, {})), rules::Match::Yes);
    EXPECT_EQ(test("Creature.blockedThisTurn", filled(other, {})), rules::Match::No);
    game->getCombat().setAttacks({});
    EXPECT_EQ(test("Creature.blockedThisTurn", filled(blocker, {})), rules::Match::No);
    // Zones: factsOf reads the zone a card is in.
    Server_Card *inHand = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    const rules::CardFacts handFacts = serverrules::factsOf(server.library, inHand, true);
    EXPECT_EQ(test("Card.inZoneHand", handFacts), rules::Match::Yes);
    EXPECT_EQ(test("Card.inZoneGraveyard", handFacts), rules::Match::No);
    EXPECT_EQ(test("Card.inZoneHand", serverrules::factsOf(server.library, blocker, true)), rules::Match::No);
}

// BLOCKED-THIS-TURN: the block record outlives the combat, so the selector still answers after the attacks are
// cleared, answers No for a bystander, and is dropped when the blocks are unconfirmed.
TEST_F(ValidCombatZoneTest, BlockRecordOutlivesCombat)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Giant");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    ASSERT_TRUE(attacker && blocker && other);
    setCombat(game, attacker, blocker);
    auto test = [&](Server_Card *card) {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        serverrules::fillCombatRelations(facts, card, nullptr, nullptr, game->getCombat(), nullptr);
        return rules::ValidSelector::parse(QStringLiteral("Creature.blockedThisTurn")).matches(facts);
    };
    EXPECT_EQ(test(blocker), rules::Match::Yes); // live combat
    game->noteBlocksLocked(true);
    game->getCombat().setAttacks({});
    EXPECT_EQ(test(blocker), rules::Match::Yes); // past the combat
    EXPECT_EQ(test(other), rules::Match::No);
    game->noteBlocksLocked(false);
    EXPECT_EQ(test(blocker), rules::Match::No); // blocks unconfirmed
}

// A real block lock through the confirm command records the blockers, so a lock path that skips the record fails
// here (the direct noteBlocksLocked call above cannot catch that).
TEST_F(ValidCombatZoneTest, BlockRecordFromTheConfirmPath)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Giant");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_TRUE(attacker && blocker);
    setCombat(game, attacker, blocker, /*settled=*/false);
    game->getCombat().setAttackersConfirmed(true);
    game->setActivePhase(6);
    Command_ConfirmCombat cmd;
    cmd.set_step(Command_ConfirmCombat::BLOCKERS);
    cmd.set_force(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    ASSERT_TRUE(game->getCombat().getBlockersConfirmed());
    game->getCombat().setAttacks({});
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Creature.blockedThisTurn"))
                  .matches(serverrules::factsOf(server.library, blocker, true)),
              rules::Match::Yes);
}

} // namespace
