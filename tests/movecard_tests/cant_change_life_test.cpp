/** @file cant_change_life_test.cpp
 *  @brief CantChangeLife / CantGainLife statics (permanent and Effect) and `AddType$ ChosenType`. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_life_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"setlife", "Name:Test SetLife\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 7\n"},
    {"lock", "Name:Test Lock\nManaCost:8\nTypes:Artifact\nS:Mode$ CantChangeLife | ValidPlayer$ You\n"},
    {"nogain", "Name:Test NoGain\nManaCost:2\nTypes:Artifact\nS:Mode$ CantGainLife | ValidPlayer$ Player.Opponent\n"},
    {"ward", "Name:Test Ward\nManaCost:2 W\nTypes:Instant\nA:SP$ Effect | Duration$ UntilYourNextTurn | "
             "StaticAbilities$ STCantChange\nSVar:STCantChange:Mode$ CantChangeLife | ValidPlayer$ You\n"},
    {"mimic", "Name:Test Mimic\nManaCost:2\nTypes:Artifact Creature Shapeshifter\nPT:2/1\n"
              "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType\n"},
    {"throne", "Name:Test Throne\nManaCost:4\nTypes:Artifact\n"
               "S:Mode$ Panharmonicon | ValidCard$ Creature.Other+YouCtrl+ChosenType\n"},
    {"herald",
     "Name:Test Herald\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"nopay", "Name:Test NoPay\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell,Activated | ForCost$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test SetLife", "Test Lock", "Test NoGain", "Test NoPay", "Test Ward", "Test Mimic",
                             "Test Throne", "Test Herald"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class CantChangeLifeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(CantChangeLifeTest, APermanentLocksItsControllersLifeButNotManualPlay)
{
    startGame();
    put(players[0], "Test Lock", ZoneNames::TABLE);
    EXPECT_FALSE(serverrules::canGainLife(players[0]));
    EXPECT_FALSE(serverrules::canLoseLife(players[0]));
    EXPECT_TRUE(serverrules::canLoseLife(players[1]));
    EXPECT_EQ(serverrules::payableLife(players[0]), 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test SetLife", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    players[0]->changeLife(-3, ges); // manual changes and undo are never locked
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
}

TEST_F(CantChangeLifeTest, CantPayLifeStopsPaymentButNotLifeLoss)
{
    startGame();
    put(players[0], "Test NoPay", ZoneNames::TABLE);
    // Paying is locked for everyone (ValidPlayer$ Player); losing life (damage) is not.
    EXPECT_FALSE(serverrules::canPayLife(players[0]));
    EXPECT_TRUE(serverrules::canLoseLife(players[0]));
    EXPECT_EQ(serverrules::payableLife(players[0]), 0);
    EXPECT_FALSE(serverrules::canPayLife(players[1]));
    EXPECT_EQ(serverrules::payableLife(players[1]), 0);
}

TEST_F(CantChangeLifeTest, CantGainLifeStopsOnlyOpponentsGaining)
{
    startGame();
    put(players[0], "Test NoGain", ZoneNames::TABLE);
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
    EXPECT_FALSE(serverrules::canGainLife(players[1]));
    EXPECT_TRUE(serverrules::canLoseLife(players[1]));
}

TEST_F(CantChangeLifeTest, AResolvedEffectLocksLifeAndUndoLifts)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Ward", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(serverrules::canLoseLife(players[0]));
    EXPECT_TRUE(serverrules::canLoseLife(players[1]));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(serverrules::canLoseLife(players[0]));
}

TEST_F(CantChangeLifeTest, ChosenTypeIsAddedToTheSource)
{
    startGame();
    Server_Card *mimic = put(players[0], "Test Mimic", ZoneNames::TABLE);
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, mimic).contains("Elf"));
    mimic->setChosenType("Elf");
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, mimic).contains("Elf"));
    EXPECT_TRUE(serverrules::factsOf(server.library, mimic, true, false, false, nullptr).types.contains("Elf"));
}

TEST_F(CantChangeLifeTest, ADoublerReadsItsOwnChosenType)
{
    startGame();
    put(players[0], "Test Throne", ZoneNames::TABLE)->setChosenType("Elf");
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::HAND);
    GameCommand command;
    Command_MoveCard &move = *command.MutableExtension(Command_MoveCard::ext);
    move.set_start_zone(ZoneNames::HAND);
    move.set_target_zone(ZoneNames::TABLE);
    move.set_start_player_id(players[0]->getPlayerId());
    move.set_target_player_id(players[0]->getPlayerId());
    move.mutable_cards_to_move()->add_card()->set_card_id(herald->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    int members = 0; // G1a: identical offers share a token; count the triggers it stands for
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        members += card->isOfferedTrigger() ? card->getOfferCount() : 1;
    }
    EXPECT_EQ(members, 2);
}
