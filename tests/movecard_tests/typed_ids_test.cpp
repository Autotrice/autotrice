/** @file typed_ids_test.cpp
 *  @brief web#856 C1: players sent by name are also sent by id, in the same order.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

#include <libcockatrice/protocol/pb/command_set_player_order.pb.h>
#include <libcockatrice/protocol/pb/event_player_order_changed.pb.h>

using TypedIdsTest = notice_state_test::NoticeStateTestBase;

TEST_F(TypedIdsTest, GoaderIdsMatchGoaderNames)
{
    if (!addForge("d/disrupt_decorum.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    cast(players[0], QStringLiteral("Disrupt Decorum"));
    ServerInfo_Card info;
    bear->getInfo(&info, false);
    ASSERT_EQ(info.goaded_by_size(), 1);
    EXPECT_EQ(info.goaded_by(0), "A");
    ASSERT_EQ(info.goaded_by_player_ids_size(), 1);
    EXPECT_EQ(info.goaded_by_player_ids(0), pid(0));
}

TEST_F(TypedIdsTest, ThePlayerOrderIsSentByIdToo)
{
    startGame();
    uis[0]->seen.clear();
    concede(players[1]); // seats can be reordered only between games
    GameCommand reorder;
    auto *cmd = reorder.MutableExtension(Command_SetPlayerOrder::ext);
    cmd->add_player_names("B");
    cmd->add_player_names("A");
    Server_Player *host = players[0]->getPlayerId() == game->getHostId() ? players[0] : players[1];
    ASSERT_EQ(command(host, reorder), Response::RespOk);
    bool seen = false;
    for (const GameEvent &event : uis[0]->seen) {
        if (!event.HasExtension(Event_PlayerOrderChanged::ext)) {
            continue;
        }
        const auto &order = event.GetExtension(Event_PlayerOrderChanged::ext);
        seen = true;
        ASSERT_EQ(order.player_ids_size(), order.player_names_size());
        for (int i = 0; i < order.player_ids_size(); ++i) {
            const auto *player = game->getPlayers().value(order.player_ids(i));
            ASSERT_NE(player, nullptr);
            EXPECT_EQ(player->getUserInfo()->name(), order.player_names(i));
        }
    }
    EXPECT_TRUE(seen);
}
