/** @file server_shared_address_test.cpp
 *  @brief Tests for telling a game participant how many clients share its address, so the client can
 *         pace requests that are limited per address (Scryfall). @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_game.h"
#include "movecard_tests/server_test_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QCoreApplication>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>
#include <vector>

namespace
{
class FirstRng : public RNG_Abstract
{
    unsigned int rand(int min, int) override
    {
        return min;
    }
} firstRng;

/// A session that keeps everything the server sends it, and can be given an address like a real socket.
class RecordingUser : public Server_AbstractUserInterface
{
public:
    QList<GameEventContainer> gameEvents;

    RecordingUser(Server *server, const char *name, const char *address) : Server_AbstractUserInterface(server)
    {
        ServerInfo_User info;
        info.set_name(name);
        info.set_address(address);
        setUserInfo(info);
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
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &item) override
    {
        gameEvents.append(item);
    }

    /// Every shared-address count delivered to this user in a private player-properties update.
    QList<int> sharedAddressCounts() const
    {
        QList<int> counts;
        for (const GameEventContainer &container : gameEvents) {
            for (const GameEvent &event : container.event_list()) {
                if (!event.HasExtension(Event_PlayerPropertiesChanged::ext)) {
                    continue;
                }
                const Event_PlayerPropertiesChanged &changed = event.GetExtension(Event_PlayerPropertiesChanged::ext);
                if (changed.player_properties().has_shared_address_count() &&
                    event.player_id() == changed.player_properties().player_id()) {
                    counts.append(changed.player_properties().shared_address_count());
                }
            }
        }
        return counts;
    }
};

/// The game-state snapshot a joining participant gets in its response.
const Event_GameStateChanged *joinedState(const ResponseContainer &rc)
{
    for (const auto &[type, message] : rc.getPostResponseQueue()) {
        if (type != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *container = static_cast<const GameEventContainer *>(message);
        for (const GameEvent &event : container->event_list()) {
            if (event.HasExtension(Event_GameStateChanged::ext)) {
                return &event.GetExtension(Event_GameStateChanged::ext);
            }
        }
    }
    return nullptr;
}

const ServerInfo_Player *entryFor(const Event_GameStateChanged &state, const char *name)
{
    for (const ServerInfo_Player &player : state.player_list()) {
        if (player.properties().user_info().name() == name) {
            return &player;
        }
    }
    return nullptr;
}

class SharedAddressTest : public ::testing::Test
{
protected:
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    RecordingUser alice{&server, "alice", "192.0.2.7"};
    RecordingUser bob{&server, "bob", "198.51.100.9"};
    RecordingUser carol{&server, "carol", "192.0.2.7"};
    RecordingUser dave{&server, "dave", "192.0.2.7"};
    RecordingUser anon1{&server, "anon1", ""};
    RecordingUser anon2{&server, "anon2", ""};
    std::unique_ptr<Server_Game> game;

    void SetUp() override
    {
        GameConfig config;
        config.creatorInfo = *alice.getUserInfo();
        config.gameId = 1;
        config.maxPlayers = 8;
        config.shareDecklistsOnLoad = false;
        game = std::make_unique<Server_Game>(config, &room);
    }

    /// Joins @p user and returns the game-state event it was sent.
    std::unique_ptr<Event_GameStateChanged> join(RecordingUser &user)
    {
        ResponseContainer response{1};
        game->addPlayer(&user, response, {});
        const Event_GameStateChanged *state = joinedState(response);
        return state ? std::make_unique<Event_GameStateChanged>(*state) : nullptr;
    }

    Server_AbstractParticipant *participantFor(RecordingUser &user)
    {
        for (auto *participant : game->getParticipants()) {
            if (participant->getUserInterface() == &user) {
                return participant;
            }
        }
        return nullptr;
    }
};

TEST_F(SharedAddressTest, APlayerAloneIsNotToldACount)
{
    auto state = join(alice);
    ASSERT_NE(state, nullptr);
    ASSERT_NE(entryFor(*state, "alice"), nullptr);
    EXPECT_FALSE(entryFor(*state, "alice")->properties().has_shared_address_count());
    EXPECT_TRUE(alice.sharedAddressCounts().isEmpty());
}

TEST_F(SharedAddressTest, OnlyTheRecipientsOwnEntryCarriesTheCount)
{
    join(alice);
    auto bobState = join(bob);
    ASSERT_NE(bobState, nullptr);
    ASSERT_NE(entryFor(*bobState, "bob"), nullptr);
    // A different address: no sharing, and alice is not disturbed.
    EXPECT_FALSE(entryFor(*bobState, "bob")->properties().has_shared_address_count());
    EXPECT_TRUE(alice.sharedAddressCounts().isEmpty());

    auto carolState = join(carol);
    ASSERT_NE(carolState, nullptr);
    ASSERT_NE(entryFor(*carolState, "carol"), nullptr);
    EXPECT_EQ(entryFor(*carolState, "carol")->properties().shared_address_count(), 2);
    // Nobody else's entry tells carol who shares her address.
    EXPECT_FALSE(entryFor(*carolState, "alice")->properties().has_shared_address_count());
    EXPECT_FALSE(entryFor(*carolState, "bob")->properties().has_shared_address_count());
    // Alice, already behind that address, is told privately about the new client.
    EXPECT_EQ(alice.sharedAddressCounts(), QList<int>{2});
    EXPECT_TRUE(bob.sharedAddressCounts().isEmpty());
}

TEST_F(SharedAddressTest, LeavingRestoresTheRemainingClientsBudget)
{
    join(alice);
    join(carol);
    join(dave);
    ASSERT_EQ(alice.sharedAddressCounts(), (QList<int>{2, 3}));

    auto *carolParticipant = participantFor(carol);
    ASSERT_NE(carolParticipant, nullptr);
    game->removeParticipant(carolParticipant, Event_Leave::USER_LEFT);

    EXPECT_EQ(alice.sharedAddressCounts(), (QList<int>{2, 3, 2}));
    EXPECT_EQ(dave.sharedAddressCounts(), QList<int>{2});
    EXPECT_EQ(game->getSharedAddressCount(participantFor(alice)), 2);
}

TEST_F(SharedAddressTest, EmptyAddressesNeverGroup)
{
    join(anon1);
    join(anon2);
    EXPECT_EQ(game->getSharedAddressCount(participantFor(anon1)), 1);
    EXPECT_EQ(game->getSharedAddressCount(participantFor(anon2)), 1);
    EXPECT_TRUE(anon1.sharedAddressCounts().isEmpty());
}
} // namespace

RNG_Abstract *rng = &firstRng;

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
