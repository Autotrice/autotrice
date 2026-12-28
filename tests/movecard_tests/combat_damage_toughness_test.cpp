/** @file combat_damage_toughness_test.cpp
 *  @brief Tests for `S: Mode$ CombatDamageToughness`: combat damage assigned by toughness. Scripts are made-up cards in
 * Forge syntax.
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"tree", "Name:Test Tree\nManaCost:1 G\nTypes:Enchantment\nS:Mode$ CombatDamageToughness | ValidCard$ Creature\n"},
    {"knot", "Name:Test Knot\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ CombatDamageToughness | ValidCard$ Creature.powerLTtoughness+YouCtrl\n"},
    {"turn", "Name:Test Turn\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ CombatDamageToughness | Condition$ PlayerTurn | ValidCard$ Creature\n"},
    {"oath", "Name:Test Oath\nManaCost:W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Cdt\n"
             "SVar:Cdt:Mode$ CombatDamageToughness | ValidCard$ Creature.YouCtrl\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Wall", "Test Spider", "Test Duelist", "Test Star", "Test Tree",
                             "Test Knot", "Test Turn", "Test Oath"}) {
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

class ToughnessDamageTest : public ::testing::Test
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

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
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

TEST_F(ToughnessDamageTest, AttackersAssignToughness)
{
    startGame();
    put(players[0], "Test Tree");
    Server_Card *wall = put(players[0], "Test Spider");
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *star = put(players[0], "Test Star"); // */2: only the toughness is needed
    attackAndAdvance({wall, duelist, star});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - (3 + 1 + 2));
}

TEST_F(ToughnessDamageTest, OnlyCreaturesWithGreaterToughnessAndControllerMatch)
{
    startGame();
    put(players[0], "Test Knot");
    Server_Card *spider = put(players[0], "Test Spider");
    Server_Card *duelist = put(players[0], "Test Duelist");
    Server_Card *theirs = put(players[1], "Test Spider");
    attackAndAdvance({spider, duelist});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], theirs, 0, spider->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3); // the duelist still uses power
    EXPECT_EQ(spider->getDamage(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "3 damage kills their 1/3";
}

TEST_F(ToughnessDamageTest, BlockersAssignToughnessOnlyWhileTheConditionHolds)
{
    startGame();
    put(players[1], "Test Turn"); // its controller is not the active player
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(ToughnessDamageTest, ABlockingWallDealsItsToughness)
{
    startGame();
    put(players[1], "Test Tree");
    Server_Card *spider = put(players[0], "Test Spider");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({spider});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, 0, spider->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "4 damage kills the 1/3";
}

TEST_F(ToughnessDamageTest, AnEffectGrantsItUntilEndOfTurn)
{
    startGame();
    Server_Card *spider = put(players[0], "Test Spider");
    Server_Card *spell = put(players[0], "Test Oath", ZoneNames::STACK);
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    GameEventStorage r;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, r), Response::RespOk);
    attackAndAdvance({spider});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}
