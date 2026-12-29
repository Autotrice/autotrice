/** @file endturn_test.cpp
 *  @brief EndTurn: exile the stack and end the turn
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"Test End Turn", "Name:Test End Turn\nManaCost:1 U\nTypes:Instant\nA:SP$ EndTurn\n"},
    {"Test End Chain", "Name:Test End Chain\nManaCost:1 U\nTypes:Instant\n"
                       "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBEnd\nSVar:DBEnd:DB$ EndTurn\n"},
    {"Test End Bad", "Name:Test End Bad\nManaCost:1 U\nTypes:Instant\nA:SP$ EndTurn | Defined$ You\n"},
    {"Test Watcher", "Name:Test Watcher\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                     "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                     "Execute$ TrigDraw | TriggerDescription$ At the beginning of your end step, draw a card.\n"
                     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test End Turn", "main");
        deck.addCard("Test End Chain", "main");
        deck.addCard("Test End Bad", "main");
        deck.addCard("Test Watcher", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EndturnTest : public ::testing::Test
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

int stackTotal(Server_Game *game)
{
    int total = 0;
    for (auto *abstract : game->getPlayers()) {
        auto *p = qobject_cast<Server_Player *>(abstract);
        total += p && p->getZones().contains(ZoneNames::STACK)
                     ? p->getZones().value(ZoneNames::STACK)->getCards().size()
                     : 0;
    }
    return total;
}

TEST_F(EndturnTest, ExilesTheStackAndEndsTheTurn)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    Server_Player *other = players[(before + 1) % 3];
    game->setActivePhase(3);
    Server_Card *bystander = put(other, "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bystander, nullptr);
    const QString bystanderName = bystander->getName();
    const int exileBefore = zone(other, ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test End Turn", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::EXILE)->getCards().size(), exileBefore + 1);
    EXPECT_EQ(zone(other, ZoneNames::EXILE)->getCards().last()->getName(), bystanderName);
    EXPECT_EQ(stackTotal(game), 0);
    EXPECT_EQ(zone(caster, ZoneNames::GRAVE)->getCards().last()->getName(), QStringLiteral("Test End Turn"));
    EXPECT_NE(game->getActivePlayer(), before);
}

TEST_F(EndturnTest, EndStepTriggersDoNotFire)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    put(caster, "Test Watcher");
    game->setActivePhase(9);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test End Turn", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), before);
    EXPECT_EQ(stackTotal(game), 0); // no offered end-step trigger
    for (auto *abstract : game->getPlayers()) {
        auto *p = qobject_cast<Server_Player *>(abstract);
        for (Server_Card *c : zone(p, ZoneNames::EXILE)->getCards()) {
            EXPECT_FALSE(c->isOfferedTrigger());
        }
    }
}

TEST_F(EndturnTest, EndStepTriggersFireWhenTheTurnIsPassedNormally)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    put(caster, "Test Watcher");
    game->setActivePhase(9);
    game->passTurn(); // G3: the pass halts in the end step, where the trigger went on the stack
    EXPECT_EQ(game->getActivePlayer(), before);
    EXPECT_EQ(zone(caster, ZoneNames::STACK)->getCards().size(), 1); // the control: the trigger is offered
    game->passTurn();
    EXPECT_NE(game->getActivePlayer(), before);
    EXPECT_EQ(zone(caster, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(EndturnTest, AbilitiesOnTheStackAreExiledToo)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *watcherOwner = players[first];
    put(watcherOwner, "Test Watcher");
    game->setActivePhase(9);
    game->passTurn(); // the end-step trigger is offered onto the stack
    ASSERT_EQ(zone(watcherOwner, ZoneNames::STACK)->getCards().size(), 1);
    ASSERT_TRUE(zone(watcherOwner, ZoneNames::STACK)->getCards().first()->isOfferedTrigger());
    const int exileBefore = zone(watcherOwner, ZoneNames::EXILE)->getCards().size();
    const int now = game->getActivePlayer();
    Server_Player *caster = players[now];
    game->setActivePhase(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test End Turn", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(stackTotal(game), 0);
    EXPECT_NE(game->getActivePlayer(), now);
    // The ability is a token: moving it off the stack ends it, nothing lands in exile.
    EXPECT_EQ(zone(watcherOwner, ZoneNames::EXILE)->getCards().size(), exileBefore);
}

TEST_F(EndturnTest, RestOfTheChainRunsBeforeTheTurnEnds)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    game->setActivePhase(3);
    const int hand = zone(caster, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test End Chain", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_NE(game->getActivePlayer(), before);
}

TEST_F(EndturnTest, UndoIsRefusedAndChangesNothing)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    game->setActivePhase(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test End Turn", ZoneNames::STACK), ges), Response::RespOk);
    const int now = game->getActivePlayer();
    GameEventStorage undoGes;
    EXPECT_NE(undoResolve(caster, undoGes), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), now);
    EXPECT_EQ(zone(caster, ZoneNames::GRAVE)->getCards().last()->getName(), QStringLiteral("Test End Turn"));
}

TEST_F(EndturnTest, ExtraParameterStaysManual)
{
    startGame();
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    game->setActivePhase(3);
    GameEventStorage ges;
    Server_Card *spell = put(caster, "Test End Bad", ZoneNames::STACK);
    const int gapsBefore = game->gapRecorder().total();
    EXPECT_EQ(resolve(caster, spell, ges), Response::RespContextError);
    EXPECT_GT(game->gapRecorder().total(), gapsBefore); // the refusal is on record
    EXPECT_EQ(game->getActivePlayer(), before);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(EndturnTest, AutomationOffLeavesTheTurnAlone)
{
    startGame(false, false);
    const int before = game->getActivePlayer();
    Server_Player *caster = players[before];
    GameEventStorage ges;
    Server_Card *spell = put(caster, "Test End Turn", ZoneNames::STACK);
    const int exileBefore = zone(caster, ZoneNames::EXILE)->getCards().size();
    resolve(caster, spell, ges);
    EXPECT_EQ(game->getActivePlayer(), before);
    EXPECT_EQ(zone(caster, ZoneNames::EXILE)->getCards().size(), exileBefore);
    EXPECT_NE(spell->getZone()->getName(), QString(ZoneNames::EXILE));
}

} // namespace
