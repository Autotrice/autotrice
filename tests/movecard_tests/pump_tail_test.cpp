/** @file pump_tail_test.cpp
 *  @brief PUMP-TAIL: Pump links with AtEOT$ (sacrifice, destroy or exile the pumped permanent at the next end step) and
 *         Animate RemoveKeywords$, with undo and automation off.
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
const char *kScripts[][2] = {
    {"rush", "Name:Reckless Rush\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2 | "
             "KW$ Haste | AtEOT$ Sacrifice\n"},
    {"doom", "Name:Doomed Surge\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +1 | "
             "AtEOT$ Destroy\n"},
    {"fade", "Name:Fading Gift\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +1 | "
             "AtEOT$ Library\n"},
    {"exilepump", "Name:Test Exile Pump\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying | "
                  "ReplaceDyingDefined$ Targeted\n"},
    {"keeparound", "Name:Test Keep Around\nManaCost:1 U\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying "
                   "| LeaveBattlefield$ Exile | Duration$ Permanent\n"},
    {"smite", "Name:Test Smite\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"bear", "Name:Grizzly Test\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"drake", "Name:Drake Test\nManaCost:1 U\nTypes:Creature Drake\nPT:2/2\nK:Flying\n"},
    {"ground", "Name:Grounding Test\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | "
               "RemoveKeywords$ Flying | Duration$ Permanent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Reckless Rush", "Doomed Surge", "Fading Gift", "Grizzly Test", "Drake Test",
                             "Grounding Test", "Test Exile Pump", "Test Keep Around", "Test Smite"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpTailTest : public ::testing::Test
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

TEST_F(PumpTailTest, PumpAtEotSacrificesThePumpedCreatureAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardId, bear->getId());
    game->setActivePhase(10);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2); // the bear and the spell
}

TEST_F(PumpTailTest, ReplaceDyingExilesTheCreatureInsteadOfDying)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *pump = put(players[0], "Test Exile Pump", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pump, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], pump), Response::RespOk);
    Server_Card *smite = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], smite, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], smite), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2); // both spells
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1); // the bear
}

TEST_F(PumpTailTest, LeaveBattlefieldExilesInsteadOfTheGraveyard)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *keep = put(players[0], "Test Keep Around", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], keep, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], keep), Response::RespOk);
    Server_Card *smite = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], smite, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], smite), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2); // both spells
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1); // the bear
}

TEST_F(PumpTailTest, PumpAtEotDestroyDestroysAtTheEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Doomed Surge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(PumpTailTest, UndoTakesTheDutyBackWithThePump)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(PumpTailTest, UndoOfTheEndStepMoveBringsTheCreatureBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    game->setActivePhase(10);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(PumpTailTest, ACreatureThatLeftIsLeftAlone)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    game->setActivePhase(10);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size() > 0, true);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(PumpTailTest, LibraryAtEotStaysManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fading Gift", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    resolve(players[0], spell);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpTailTest, AutomationOffLeavesEverythingManual)
{
    automate = false;
    startGame();
    Server_Card *bear = put(players[0], "Grizzly Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Reckless Rush", ZoneNames::STACK);
    arrow(players[0], spell, bear);
    resolve(players[0], spell);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(PumpTailTest, AnimateRemoveKeywordsTakesFlyingAwayAndUndoRestoresIt)
{
    startGame();
    Server_Card *drake = put(players[0], "Drake Test", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Grounding Test", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, drake), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().removeKeywords, QStringList{"Flying"});
    EXPECT_EQ(game->getEotBuffs().first().duration.kind, serverrules::Duration::Kind::Permanent);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}
