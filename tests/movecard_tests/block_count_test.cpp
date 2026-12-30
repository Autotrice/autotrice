/** @file block_count_test.cpp
 *  @brief CanBlockAmount$ / CanBlockAny$: blocking additional creatures. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/rules/block_count_grant.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Soldier\nPT:5/5\n"
              "S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ 1\n"},
    {"hydra", "Name:Test Hydra\nManaCost:4 G\nTypes:Creature Hydra\nPT:1/9\n"
              "S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAny$ True\n"},
    {"drill", "Name:Test Drill\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | CanBlockAmount$ 1\n"},
    {"marshal", "Name:Test Marshal\nManaCost:3 W\nTypes:Creature Soldier\nPT:4/4\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ X\n"
                "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Ogre", "Test Guard", "Test Hydra", "Test Drill",
                             "Test Drill", "Test Marshal"}) {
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
constexpr int kMain2 = 9;

class BlockCountTest : public ::testing::Test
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                       {"Test Ogre", "3/3"},
                                                                       {"Test Guard", "5/5"},
                                                                       {"Test Marshal", "4/4"},
                                                                       {"Test Hydra", "1/9"}};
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

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }
};

static Response::ResponseCode dealRaw(Server_Player *player,
                                      GameEventStorage &ges,
                                      ResponseContainer &rc,
                                      bool preview = false,
                                      const QList<CombatAssignment> &assignments = {})
{
    Command_DealCombatDamage cmd;
    cmd.set_preview(preview);
    for (const CombatAssignment &a : assignments) {
        cmd.add_assignments()->CopyFrom(a);
    }
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

CombatAssignment
assignment(int sourcePlayer, int sourceCard, int targetPlayer, int amount, bool poison = false, bool lifelink = false)
{
    CombatAssignment a;
    a.set_source_player_id(sourcePlayer);
    a.set_source_card_id(sourceCard);
    a.set_target_player_id(targetPlayer);
    a.set_amount(amount);
    a.set_poison(poison);
    a.set_lifelink(lifelink);
    return a;
}

TEST_F(BlockCountTest, TheCreatureBlocksOneAdditionalAttackerAndDividesItsDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *guard = put(players[1], "Test Guard");
    attackAndAdvance({bear, ogre, other});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], guard, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], guard, 0, ogre->getId(), b), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, guard->getId()), 2);
    EXPECT_NE(block(players[1], guard, 0, other->getId(), b), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, guard->getId()), 2);

    // Taking back one block keeps the other.
    ASSERT_EQ(block(players[1], guard, 0, ogre->getId(), b, false, true), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, guard->getId()), 1);
    ASSERT_EQ(block(players[1], guard, 0, ogre->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    QMap<int, int> fromGuard;
    for (const auto &a : plan->assignment()) {
        if (a.source_card_id() == guard->getId()) {
            fromGuard[a.target_card_id()] += a.amount();
        }
    }
    EXPECT_EQ(fromGuard.size(), 2);
    EXPECT_EQ(fromGuard.value(bear->getId()), 2); // lethal to the first, the rest to the last
    EXPECT_EQ(fromGuard.value(ogre->getId()), 3);
}

TEST_F(BlockCountTest, GrantsFromTwoStaticsAddUp)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b2 = put(players[0], "Test Ogre");
    Server_Card *c = put(players[0], "Test Bear");
    put(players[1], "Test Drill");
    put(players[1], "Test Drill");
    Server_Card *blocker = put(players[1], "Test Guard");
    attackAndAdvance({a, b2, c});
    GameEventStorage b;
    for (const Server_Card *attacker : {a, b2, c}) {
        ASSERT_EQ(block(players[1], blocker, 0, attacker->getId(), b), Response::RespOk);
    }
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, blocker->getId()), 3);
}

TEST_F(BlockCountTest, AnyNumberAndTheOrdinaryCreatureStillMovesItsBlock)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *c = put(players[0], "Test Ogre");
    Server_Card *hydra = put(players[1], "Test Hydra");
    Server_Card *plain = put(players[1], "Test Bear");
    attackAndAdvance({a, c});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], hydra, 0, a->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], hydra, 0, c->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], plain, 0, a->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], plain, 0, c->getId(), b), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, hydra->getId()), 2);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, plain->getId()), 1);
}

TEST_F(BlockCountTest, CountedAdditionalBlocksAreReadFromTheBoard)
{
    startGame();
    Server_Card *marshal = put(players[1], "Test Marshal");
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Ogre");
    Server_Card *c = put(players[0], "Test Bear");
    attackAndAdvance({a, b, c});
    GameEventStorage ges;
    ASSERT_EQ(block(players[1], marshal, 0, a->getId(), ges), Response::RespOk);
    ASSERT_EQ(block(players[1], marshal, 0, b->getId(), ges), Response::RespOk);
    // X counts P1's creatures: the marshal alone gives one extra, so a third block is refused.
    EXPECT_NE(block(players[1], marshal, 0, c->getId(), ges), Response::RespOk);
    // A second creature raises X to 2: the third block is allowed.
    put(players[1], "Test Bear");
    EXPECT_EQ(block(players[1], marshal, 0, c->getId(), ges), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, marshal->getId()), 3);
}

// T8-291: a resolved Pump's `CanBlockAmount$ 1` is an until-end-of-turn buff: one more blocked attacker, no more.
TEST_F(BlockCountTest, PumpBuffAddsOneBlockedAttackerThisTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *plain = put(players[1], "Test Bear");
    EndOfTurnBuff buff;
    buff.targetPlayerId = 1;
    buff.targetCardId = plain->getId();
    buff.canBlockExtra = 1;
    game->addEotBuffs({buff});
    attackAndAdvance({bear, ogre, other});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], plain, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(block(players[1], plain, 0, ogre->getId(), b), Response::RespOk);
    EXPECT_NE(block(players[1], plain, 0, other->getId(), b), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, plain->getId()), 2);
}

TEST(BlockCountSupport, CountedNumbersAreSupported)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    const auto line =
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ X"));
    EXPECT_TRUE(rules::BlockCountGrant::parse(line, svars).supported());
    EXPECT_FALSE(rules::BlockCountGrant::parse(line, {}).supported()) << "X with no SVar stays manual";
}

TEST(BlockCountSupport, FixedNumbersAreSupported)
{
    auto reasons = [](const QString &line) {
        const rules::CardFace face;
        return rules::checkStaticLine(face, rules::ScriptAbility::parse(line));
    };
    EXPECT_TRUE(reasons("Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ 1").isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | "
                        "AddKeyword$ Vigilance | CanBlockAmount$ 1")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature.YouCtrl | CanBlockAny$ True").isEmpty());
    EXPECT_FALSE(reasons("Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ X").isEmpty());
}

} // namespace
