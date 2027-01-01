/** @file server_prerelease_pool_test.cpp
 *  @brief Prerelease event pools: submit once, fetch, host-only clear, refusals (cockatrice-commander#719).
 *  @ingroup Tests
 */

#include "game/server_game.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_prerelease_pools.h"
#include "server_protocolhandler.h"
#include "server_room.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/response_prerelease_pool.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/game_role_info.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class FakeServer : public Server
{
public:
    explicit FakeServer(Server_DatabaseInterface *db) : Server()
    {
        setDatabaseInterface(db);
    }
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
};

class PoolHandler : public Server_ProtocolHandler
{
public:
    PoolHandler(Server *server_, Server_DatabaseInterface *db) : Server_ProtocolHandler(server_, db)
    {
    }
    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }
    void authenticate(const std::string &name)
    {
        ServerInfo_User user;
        user.set_name(name);
        user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
        setUserInfo(user);
        authState = PasswordRight;
    }

    Response last;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            last = item.response();
        }
    }
};

PrereleasePoolCard poolCard(const std::string &name, unsigned count = 1)
{
    PrereleasePoolCard card;
    card.set_name(name);
    card.set_set("eoe");
    card.set_collector_number("1");
    card.set_count(count);
    return card;
}

class PrereleasePoolTest : public ::testing::Test
{
protected:
    static constexpr int kEvent = 7;
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    PoolHandler host{&server, &db};
    PoolHandler alice{&server, &db};
    PoolHandler bob{&server, &db};

    void SetUp() override
    {
        host.authenticate("host");
        alice.authenticate("alice");
        bob.authenticate("bob");
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
        GameConfig config{.creatorInfo = host.copyUserInfo(false),
                          .gameId = kEvent,
                          .description = "pool test",
                          .maxPlayers = 4,
                          .prereleaseEvent = true};
        auto *lobby = new Server_Game(config, room);
        for (PoolHandler *who : {&host, &alice, &bob}) {
            ResponseContainer rc(0);
            lobby->addPlayer(who, rc, GameRoleInfo{.isJudge = false, .isSpectator = false}, false);
        }
        room->addGame(lobby);
        server.getPrereleasePools().registerEvent(kEvent, "host");
    }

    void TearDown() override
    {
        delete room;
        room = nullptr;
    }

    template <class Cmd> const Response_PrereleasePool &send(PoolHandler &who, const Cmd &cmd)
    {
        CommandContainer cont;
        cont.set_cmd_id(1);
        cont.add_session_command()->MutableExtension(Cmd::ext)->CopyFrom(cmd);
        who.last.Clear();
        who.processCommandContainer(cont);
        return who.last.GetExtension(Response_PrereleasePool::ext);
    }

    const Response_PrereleasePool &
    submit(PoolHandler &who, std::initializer_list<PrereleasePoolCard> cards, int event = kEvent)
    {
        Command_PrereleasePoolSubmit cmd;
        cmd.set_event_id(event);
        for (const auto &c : cards) {
            *cmd.add_card() = c;
        }
        return send(who, cmd);
    }

    const Response_PrereleasePool &get(PoolHandler &who, const std::string &user = {})
    {
        Command_PrereleasePoolGet cmd;
        cmd.set_event_id(kEvent);
        cmd.set_user_name(user);
        return send(who, cmd);
    }

    const Response_PrereleasePool &clear(PoolHandler &who, const std::string &user)
    {
        Command_PrereleasePoolClear cmd;
        cmd.set_event_id(kEvent);
        cmd.set_user_name(user);
        return send(who, cmd);
    }

    const Response_PrereleasePool &
    update(PoolHandler &who, std::initializer_list<PrereleasePoolCard> cards, int event = kEvent)
    {
        Command_PrereleasePoolUpdate cmd;
        cmd.set_event_id(event);
        for (const auto &c : cards) {
            *cmd.add_card() = c;
        }
        return send(who, cmd);
    }
};

TEST_F(PrereleasePoolTest, UpdateNeedsTheTradingWindow)
{
    ASSERT_EQ(submit(alice, {poolCard("Grunt", 3)}).status(), Response_PrereleasePool::OK);
    EXPECT_EQ(update(alice, {poolCard("Dragon")}).status(), Response_PrereleasePool::WINDOW_CLOSED);
    EXPECT_EQ(alice.last.response_code(), Response::RespContextError);

    server.getPrereleasePools().setTradingWindow(kEvent, true);
    EXPECT_EQ(update(alice, {poolCard("Dragon")}).status(), Response_PrereleasePool::OK);
    EXPECT_EQ(get(alice).card(0).name(), "Dragon");
    // Only a player with a pool updates, and only in an event that exists.
    EXPECT_EQ(update(bob, {poolCard("Bear")}).status(), Response_PrereleasePool::NO_POOL);
    EXPECT_EQ(update(alice, {poolCard("Bear")}, kEvent + 1).status(), Response_PrereleasePool::NO_SUCH_EVENT);

    server.getPrereleasePools().setTradingWindow(kEvent, false);
    EXPECT_EQ(update(alice, {poolCard("Bear")}).status(), Response_PrereleasePool::WINDOW_CLOSED);
}

TEST_F(PrereleasePoolTest, ARestoredEventKeepsItsTradingWindow)
{
    server.getPrereleasePools().restoreEvent(kEvent + 1, "host", "CODE12", {}, true);
    EXPECT_TRUE(server.getPrereleasePools().tradingWindowOpen(kEvent + 1));
    EXPECT_FALSE(server.getPrereleasePools().tradingWindowOpen(kEvent));
}

// #4682: a card's text fields are bounded.
TEST_F(PrereleasePoolTest, AnOversizedCardTextIsRefused)
{
    EXPECT_EQ(submit(alice, {poolCard(std::string(256, 'x'))}).status(), Response_PrereleasePool::INVALID);
    PrereleasePoolCard card = poolCard("Grunt");
    card.set_provider_id(std::string(100000, 'x'));
    EXPECT_EQ(submit(alice, {card}).status(), Response_PrereleasePool::INVALID);
    EXPECT_EQ(submit(alice, {poolCard(std::string(255, 'x'))}).status(), Response_PrereleasePool::OK);
}

TEST_F(PrereleasePoolTest, SubmitThenFetchOwnPool)
{
    EXPECT_EQ(submit(alice, {poolCard("Grunt", 3), poolCard("Dragon")}).status(), Response_PrereleasePool::OK);
    EXPECT_EQ(alice.last.response_code(), Response::RespOk);

    const auto &pool = get(alice);
    EXPECT_EQ(pool.status(), Response_PrereleasePool::OK);
    EXPECT_EQ(pool.user_name(), "alice");
    ASSERT_EQ(pool.card_size(), 2);
    EXPECT_EQ(pool.card(0).name(), "Grunt");
    EXPECT_EQ(pool.card(0).count(), 3u);
    EXPECT_EQ(pool.card(1).set(), "eoe");
}

TEST_F(PrereleasePoolTest, SecondSubmitIsRefusedAndKeepsTheFirstPool)
{
    submit(alice, {poolCard("Grunt")});
    const auto &again = submit(alice, {poolCard("Black Lotus")});
    EXPECT_EQ(again.status(), Response_PrereleasePool::ALREADY_SUBMITTED);
    EXPECT_EQ(alice.last.response_code(), Response::RespContextError);
    EXPECT_FALSE(again.message().empty());
    EXPECT_EQ(get(alice).card(0).name(), "Grunt");
}

TEST_F(PrereleasePoolTest, HostClearsAPoolSoThePlayerCanSubmitAgain)
{
    submit(alice, {poolCard("Grunt")});
    EXPECT_EQ(clear(bob, "alice").status(), Response_PrereleasePool::NOT_HOST);
    EXPECT_EQ(bob.last.response_code(), Response::RespFunctionNotAllowed);
    EXPECT_EQ(get(alice).status(), Response_PrereleasePool::OK);

    EXPECT_EQ(clear(host, "alice").status(), Response_PrereleasePool::OK);
    EXPECT_EQ(get(alice).status(), Response_PrereleasePool::NO_POOL);
    EXPECT_EQ(submit(alice, {poolCard("Dragon")}).status(), Response_PrereleasePool::OK);
    EXPECT_EQ(clear(host, "nobody").status(), Response_PrereleasePool::NO_POOL);
}

TEST_F(PrereleasePoolTest, OnlyTheHostSeesOtherPlayersPools)
{
    submit(alice, {poolCard("Grunt")});
    EXPECT_EQ(get(bob, "alice").status(), Response_PrereleasePool::NOT_HOST);
    EXPECT_EQ(bob.last.GetExtension(Response_PrereleasePool::ext).card_size(), 0);
    EXPECT_EQ(get(host, "alice").card_size(), 1);
    EXPECT_EQ(get(bob).status(), Response_PrereleasePool::NO_POOL);
}

TEST_F(PrereleasePoolTest, RefusesUnknownEventsAndMalformedPools)
{
    EXPECT_EQ(submit(alice, {poolCard("Grunt")}, 99).status(), Response_PrereleasePool::NO_SUCH_EVENT);
    EXPECT_EQ(alice.last.response_code(), Response::RespNameNotFound);
    EXPECT_EQ(submit(alice, {}).status(), Response_PrereleasePool::INVALID);
    EXPECT_EQ(submit(alice, {poolCard("")}).status(), Response_PrereleasePool::INVALID);
    EXPECT_EQ(submit(alice, {poolCard("Grunt", 0)}).status(), Response_PrereleasePool::INVALID);
    EXPECT_EQ(submit(alice, {poolCard("Grunt", Server_PrereleasePools::kMaxPoolCopies + 1)}).status(),
              Response_PrereleasePool::INVALID);
    EXPECT_EQ(get(alice).status(), Response_PrereleasePool::NO_POOL);
}

TEST_F(PrereleasePoolTest, RefusesSubmitWhenEventHasNoLobbyGame)
{
    constexpr int kOrphanEvent = kEvent + 2;
    server.getPrereleasePools().registerEvent(kOrphanEvent, "host");
    EXPECT_EQ(submit(alice, {poolCard("Grunt")}, kOrphanEvent).status(), Response_PrereleasePool::INVALID);
    EXPECT_EQ(alice.last.response_code(), Response::RespContextError);
    QList<PrereleasePoolCard> pool;
    EXPECT_EQ(server.getPrereleasePools().fetch(kOrphanEvent, "alice", "alice", pool),
              Server_PrereleasePools::Status::NoPool);
}

TEST_F(PrereleasePoolTest, EndingTheEventDropsItsPools)
{
    submit(alice, {poolCard("Grunt")});
    server.getPrereleasePools().unregisterEvent(kEvent);
    EXPECT_EQ(get(alice).status(), Response_PrereleasePool::NO_SUCH_EVENT);
    EXPECT_FALSE(server.getPrereleasePools().hasEvent(kEvent));
}

TEST_F(PrereleasePoolTest, SubmittingNeedsALogin)
{
    PoolHandler stranger{&server, &db};
    Command_PrereleasePoolSubmit cmd;
    cmd.set_event_id(kEvent);
    *cmd.add_card() = poolCard("Grunt");
    send(stranger, cmd);
    EXPECT_EQ(stranger.last.response_code(), Response::RespLoginNeeded);
}

} // namespace
