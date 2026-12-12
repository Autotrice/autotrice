/** @file remove_counter_remember_test.cpp
 *  @brief `RemoveCounter | RememberRemoved$ True`: the count of counters taken off is remembered for the later
 *         links of the resolve (`Remembered$Amount`), and the whole resolve undoes. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"remover", "Name:Test Remover\nManaCost:2\nTypes:Creature Test\nPT:2/2\n"
                "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ True | "
                "SubAbility$ DBDraw\n"
                "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ P1P1 | CounterNum$ All | RememberRemoved$ True | "
                "SubAbility$ DBDraw\n"
                "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberRemoved$ True | "
                "SubAbility$ DBDraw\n"
                "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ Any | CounterNum$ 2 | RememberRemoved$ True | "
                "SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBClean\n"
                "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Remover", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RemoveCounterRememberTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode tryActivate(Server_Card *card, int index = 0)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void finish(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
};


TEST_F(RemoveCounterRememberTest, RemovedCountDrawsAndTheWholeResolveUndoes)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), 3));
    const int plus = card->counterIdForType(QStringLiteral("+1/+1"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(plus), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 3);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getCounter(plus), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(RemoveCounterRememberTest, NothingToRemoveRemembersZeroAndResolvesCleanly)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(RemoveCounterRememberTest, FixedAmountRemovesOneAndDraws)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remover"));
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), 2));
    const int plus = card->counterIdForType(QStringLiteral("+1/+1"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(plus), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

/// Activates ability @p index with @p have +1/+1 counters, undoes it if @p undoes, and checks counters and cards drawn.
#define EXPECT_REMOVE(index, have, left, drawn)                                                                       \
    do {                                                                                                               \
        startGame();                                                                                                   \
        Server_Card *card = put(players[0], QStringLiteral("Test Remover"));                                           \
        if ((have) > 0) {                                                                                              \
            ASSERT_TRUE(card->setCounterByType(QStringLiteral("+1/+1"), (have)));                                      \
        }                                                                                                              \
        const int plus = card->counterIdForType(QStringLiteral("+1/+1"));                                              \
        const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();                                   \
        ASSERT_EQ(tryActivate(card, (index)), Response::RespOk);                                                       \
        finish(stackTop());                                                                                            \
        EXPECT_EQ(plus < 0 ? 0 : card->getCounter(plus), (left));                                                      \
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + (drawn));                         \
        if ((have) > 0) {                                                                                              \
            Command_UndoResolve undo;                                                                                  \
            ResponseContainer rc(0);                                                                                   \
            GameEventStorage ges;                                                                                      \
            ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);                                    \
            EXPECT_EQ(card->getCounter(plus), (have));                                                                 \
            EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);                               \
        }                                                                                                              \
    } while (0)

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithOneCounterRemovesOneAndRemembersOne)
{
    EXPECT_REMOVE(2, 1, 0, 1);
}

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithNoCountersResolvesCleanlyRememberingZero)
{
    EXPECT_REMOVE(2, 0, 0, 0);
}

TEST_F(RemoveCounterRememberTest, FixedKindTwoWithThreeRemovesTwo)
{
    EXPECT_REMOVE(2, 3, 1, 2);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithOneCounterRemovesOne)
{
    EXPECT_REMOVE(3, 1, 0, 1);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithNoCountersResolvesCleanly)
{
    EXPECT_REMOVE(3, 0, 0, 0);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithTwoRemovesBothAndUndoes)
{
    EXPECT_REMOVE(3, 2, 0, 2);
}

TEST_F(RemoveCounterRememberTest, AnyKindTwoWithFiveRemovesTwo)
{
    EXPECT_REMOVE(3, 5, 3, 2);
}

} // namespace
