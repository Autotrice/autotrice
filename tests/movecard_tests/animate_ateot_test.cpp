/** @file animate_ateot_test.cpp
 *  @brief ANIMATE-ATEOT: Animate with Duration$ Permanent and AtEOT$ (sacrifice, exile or destroy the animated
 *         permanent at the next end step), with undo; and a permanent that left and came back loses its duty.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
    {"sac",
     "Name:Doom Sac\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
     "Duration$ Permanent | AtEOT$ Sacrifice\n"},
    {"exi",
     "Name:Doom Exile\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
     "Duration$ Permanent | AtEOT$ Exile\n"},
    {"des",
     "Name:Doom Destroy\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
     "Duration$ Permanent | AtEOT$ Destroy\n"},
    {"hnd",
     "Name:Doom Hand\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
     "Duration$ Permanent | AtEOT$ Hand\n"},
    {"upk",
     "Name:Doom Upkeep\nManaCost:1 B\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
     "Duration$ Permanent | AtEOT$ SacrificeUpkeep\n"},
    {"mass", "Name:Doom Mass\nManaCost:1 B\nTypes:Instant\nA:SP$ AnimateAll | ValidCards$ Creature | Power$ 4 | "
             "Toughness$ 4 | AtEOT$ Exile\n"},
    {"rush", "Name:Reckless Rush\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2 | "
             "AtEOT$ Sacrifice\n"},
    {"bear", "Name:Grizzly Test\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Statue Test\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Doom Sac", "Doom Exile", "Doom Destroy", "Doom Hand", "Doom Upkeep", "Doom Mass",
                             "Reckless Rush", "Grizzly Test", "Statue Test"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateAteotTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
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

    bool automate = true;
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
                          .automateCardEffects = automate};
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player, const char *script = "r_3_1_elemental_haste")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

} // namespace

namespace
{
const char *kTable = ZoneNames::TABLE;
}

#define ZONE(p, z) (players[p]->getZones().value(z))

static void bounceAndReplay(Server_Player *player, Server_Card *card)
{
    // To hand and straight back to the battlefield: the same card, the same id.
    Server_CardZone *table = player->getZones().value(kTable);
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, table, {&move}, hand, 0, 0), Response::RespOk);
    }
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, hand, {&move}, table, 0, 0), Response::RespOk);
    }
}

TEST_F(AnimateAteotTest, SacrificeFiresAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Sac", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardId, bear->getId());
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_EQ(ZONE(0, ZoneNames::GRAVE)->getCards().size(), 2); // the bear and the spell
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(AnimateAteotTest, ExileFiresAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Exile", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_EQ(ZONE(0, ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(AnimateAteotTest, DestroyFiresAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Destroy", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_EQ(ZONE(0, ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(AnimateAteotTest, IndestructibleSurvivesDestroy)
{
    startGame();
    Server_Card *rock = put(players[0], "Statue Test", kTable);
    Server_Card *spell = put(players[0], "Doom Destroy", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, rock), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(AnimateAteotTest, UndoTakesTheDutyBackWithTheAnimation)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Sac", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
}

TEST_F(AnimateAteotTest, UndoLeavesAnEarlierDutyAlone)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *rush = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], rush, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], rush), Response::RespOk);
    Server_Card *spell = put(players[0], "Doom Exile", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1); // one duty per permanent
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEndStepDuties().size(), 1); // the pump's duty is still there
}

TEST_F(AnimateAteotTest, HandReturnsThePermanentAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Hand", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_TRUE(ZONE(0, ZoneNames::HAND)->getCards().contains(bear));
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(AnimateAteotTest, SacrificeUpkeepWaitsForTheNextUpkeep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Upkeep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10); // the end step is not the upkeep
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->nextTurn(); // player 1's turn: the next upkeep is theirs
    game->setActivePhase(1);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_EQ(ZONE(0, ZoneNames::GRAVE)->getCards().size(), 2); // the bear and the spell
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(AnimateAteotTest, AnimateAllLeavesOneDutyPerPermanent)
{
    startGame();
    Server_Card *first = put(players[0], "Grizzly Test", kTable);
    Server_Card *second = put(players[0], "Statue Test", kTable);
    Server_Card *spell = put(players[0], "Doom Mass", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getEndStepDuties().size(), 2);
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 0);
    EXPECT_EQ(ZONE(0, ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_TRUE(ZONE(0, ZoneNames::EXILE)->getCards().contains(first));
    EXPECT_TRUE(ZONE(0, ZoneNames::EXILE)->getCards().contains(second));
}

TEST_F(AnimateAteotTest, AutomationOffLeavesEverythingManual)
{
    automate = false;
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Sac", ZoneNames::STACK);
    arrow(players[0], spell, bear);
    resolve(players[0], spell);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
}

TEST_F(AnimateAteotTest, AnAnimatedCreatureThatLeftAndCameBackIsLeftAlone)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Sac", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    bounceAndReplay(players[0], bear);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
}

TEST_F(AnimateAteotTest, APumpedCreatureThatLeftAndCameBackIsLeftAlone)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    bounceAndReplay(players[0], bear);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(ZONE(0, kTable)->getCards().size(), 1);
}

TEST_F(AnimateAteotTest, ADutyStaysWhenTheCreatureChangesController)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", kTable);
    Server_Card *spell = put(players[0], "Doom Sac", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, ZONE(0, kTable), {&move}, ZONE(1, kTable), 0, 0), Response::RespOk);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
}
