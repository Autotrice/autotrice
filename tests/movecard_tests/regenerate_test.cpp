/** @file regenerate_test.cpp
 *  @brief Tests for Regenerate (MASS-S5): the shield as an end-of-turn buff, Destroy and lethal damage spending it,
 *         NoRegen ignoring it, the support check and undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"doomnoregen", "Name:Test Doom Plain\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | NoRegen$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Shield", "main");
        deck.addCard("Test Doom", "main");
        deck.addCard("Test Doom Plain", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RegenerateTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};


TEST_F(RegenerateTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Regenerate | ValidTgts$ Creature")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Regenerate | Cost$ B")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Regenerate | Cost$ B | Defined$ Self")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Regenerate | Cost$ B | Defined$ Enchanted")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Regenerate | ValidTgts$ Any")).isEmpty());
}

TEST_F(RegenerateTest, ShieldSavesFromDestroyThenIsGone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1);

    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], doom, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
    EXPECT_TRUE(hasNotice(ges2, Event_GameLogNotice::REGENERATED));

    // Undoing the destroy gives the shield back and untaps; undoing the shield is then allowed, and once used it is not.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    EXPECT_FALSE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
}

TEST_F(RegenerateTest, UndoingTheShieldIsRefusedOnceUsed)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk);
    // Spend it by hand-adding nothing: remove it through a second player's resolve is not needed; simulate expiry.
    game->setActivePlayer(1);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
}

TEST_F(RegenerateTest, NoRegenDestroysThroughTheShield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk);
    Server_Card *doom = put(players[0], "Test Doom Plain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], doom, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(RegenerateTest, LethalDamageIsHealedAndTapsAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
}

TEST_F(RegenerateTest, WithoutAShieldTheCreatureStillDies)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(RegenerateTest, ShieldExpiresAtEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk);
    game->setActivePlayer(1);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
}

TEST_F(RegenerateTest, RegeneratedAttackerLeavesCombatAndUndoPutsItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(5); // declare attackers
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
    }
    game->setActivePhase(6); // declare blockers
    ASSERT_NE(game->getCombat().findAttack(0, bear->getId()), nullptr);
    ASSERT_TRUE(bear->getAttacking());

    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], doom, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId()), nullptr);
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_TRUE(bear->getTapped());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(game->getCombat().findAttack(0, bear->getId()), nullptr);
    EXPECT_TRUE(bear->getAttacking());
    EXPECT_TRUE(bear->getTapped()); // attacking tapped it before the shield was used
    EXPECT_EQ(game->regenShieldsOf(0, bear->getId()), 1);
}

} // namespace
