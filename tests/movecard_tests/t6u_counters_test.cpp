/** @file t6u_counters_test.cpp
 *  @brief PutCounterAll's second counter set: CounterType2$, ValidCards2$ (defaulting to ValidCards$) and
 *         CounterNum2$, all on one resolve and reversed by one undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:0\nTypes:Artifact\n"},
    // Two independent sets: +1/+1 on your creatures, two charge counters on your artifacts.
    {"two_setter", "Name:Test Two Setter\nManaCost:0\nTypes:Artifact\n"
                   "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                   "ValidCards2$ Artifact.YouCtrl | CounterType2$ CHARGE | CounterNum2$ 2\n"},
    // No ValidCards2: the second kind goes on the same set as the first.
    {"shared_setter", "Name:Test Shared Setter\nManaCost:0\nTypes:Artifact\n"
                      "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                      "CounterType2$ CHARGE | CounterNum2$ 2\n"},
    // CounterNum2$ is a computed count: one charge counter per creature you control.
    {"svar_setter", "Name:Test SVar Setter\nManaCost:0\nTypes:Artifact\n"
                    "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                    "CounterType2$ CHARGE | CounterNum2$ X\n"
                    "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // A player target limits both sets to that player's permanents.
    {"targeted_setter",
     "Name:Test Targeted Setter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounterAll | Cost$ 0 | ValidTgts$ Player | ValidCards$ Creature | CounterType$ P1P1 | "
     "ValidCards2$ Artifact | CounterType2$ CHARGE\n"},
    // No CounterNum$: RemoveCounterAll takes one counter of the kind (Corrosion).
    {"rust_wiper", "Name:Test Rust Wiper\nManaCost:0\nTypes:Artifact\n"
                   "A:AB$ RemoveCounterAll | Cost$ 0 | ValidCards$ Artifact | CounterType$ RUST\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Two Setter", "Test Shared Setter", "Test SVar Setter", "Test Targeted Setter",
                             "Test Rust Wiper", "Test Bear", "Test Relic"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reason of a RESOLVE_REFUSED notice in @p ges, for diagnosing a failed resolve.
QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class T6uCountersTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library onto the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            return table->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges, int abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void drawPlayerArrow(Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }
};

TEST_F(T6uCountersTest, SecondSetPutsItsOwnKindAndUndoReversesBoth)
{
    startGame();
    Server_Card *setter = put(players[0], QStringLiteral("Test Two Setter"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *relic = put(players[0], QStringLiteral("Test Relic"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(relic, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(setter, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    EXPECT_EQ(countersOf(bear, "CHARGE"), 0);
    EXPECT_EQ(countersOf(relic, "P1P1"), 0);
    EXPECT_EQ(countersOf(relic, "CHARGE"), 2);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
    EXPECT_EQ(countersOf(relic, "CHARGE"), 0);
}

TEST_F(T6uCountersTest, MissingValidCards2SharesTheFirstSelector)
{
    startGame();
    Server_Card *setter = put(players[0], QStringLiteral("Test Shared Setter"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(bear, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(setter, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    EXPECT_EQ(countersOf(bear, "CHARGE"), 2);
}

TEST_F(T6uCountersTest, CounterNum2ReadsACountedAmount)
{
    startGame();
    Server_Card *setter = put(players[0], QStringLiteral("Test SVar Setter"));
    Server_Card *first = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *second = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(setter, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // Two creatures you control: two charge counters on each of them.
    EXPECT_EQ(countersOf(first, "CHARGE"), 2);
    EXPECT_EQ(countersOf(second, "CHARGE"), 2);
}

TEST_F(T6uCountersTest, PlayerTargetLimitsBothSets)
{
    startGame();
    Server_Card *setter = put(players[0], QStringLiteral("Test Targeted Setter"));
    Server_Card *mine = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"));
    Server_Card *theirRelic = put(players[1], QStringLiteral("Test Relic"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(theirRelic, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(setter, activated), Response::RespOk);
    drawPlayerArrow(stackTop(), players[1]);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    EXPECT_EQ(countersOf(mine, "P1P1"), 0);
    EXPECT_EQ(countersOf(theirs, "P1P1"), 1);
    EXPECT_EQ(countersOf(theirRelic, "CHARGE"), 1);
}

TEST_F(T6uCountersTest, RemoveCounterAllDefaultsToOneAndUndoRestoresIt)
{
    startGame();
    Server_Card *wiper = put(players[0], QStringLiteral("Test Rust Wiper"));
    Server_Card *relic = put(players[0], QStringLiteral("Test Relic"));
    ASSERT_NE(wiper, nullptr);
    ASSERT_NE(relic, nullptr);
    ASSERT_TRUE(relic->setCounterByType(QStringLiteral("RUST"), 2));

    GameEventStorage activated;
    ASSERT_EQ(activate(wiper, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();
    EXPECT_EQ(countersOf(relic, "RUST"), 1); // no CounterNum$: one counter, not a refusal

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(relic, "RUST"), 2);
}

} // namespace
