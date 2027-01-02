/** @file reconnect_parity_test.cpp
 *  @brief web#856 C1: a client that joins late gets the same typed state the broadcast carries, and nothing of a game
 *         that has ended.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

namespace
{
class ReconnectParityTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Draw Scry\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\n"
                                 "SVar:DBScry:DB$ Scry | ScryNum$ X\n"));
        addScript(QStringLiteral("Name:Test Blocked\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
                                 "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"));
        NoticeStateTestBase::SetUp();
    }

    /// A partial resolve, an open refusal and a lethal poison total.
    void openSome()
    {
        cast(players[0], QStringLiteral("Test Draw Scry"));
        Server_Card *blocked = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
        EXPECT_NE(resolve(players[0], blocked), Response::RespOk); // the server can't work out X: refused
        setCounter(players[1], players[1]->getPoisonCounterId(), 10);
    }

    static void expectEmpty(const Event_GameStateChanged &state)
    {
        EXPECT_FALSE(state.has_partial_reminder());
        EXPECT_EQ(state.resolve_refusals_size(), 0);
        EXPECT_EQ(state.lethal_alerts_size(), 0);
    }
};
} // namespace

TEST_F(ReconnectParityTest, AJoiningClientGetsWhatTheBroadcastCarries)
{
    startGame();
    openSome();
    const Event_GameStateChanged own = joinedAs(0);
    ASSERT_TRUE(own.has_partial_reminder());
    ASSERT_EQ(own.resolve_refusals_size(), 1);
    ASSERT_EQ(own.lethal_alerts_size(), 1);
    for (const int id : everyone()) {
        SCOPED_TRACE(id);
        EXPECT_EQ(notice_state_test::noticeFieldsOf(live(id)), notice_state_test::noticeFieldsOf(joined(id)));
    }
}

TEST_F(ReconnectParityTest, TheEndOfTheGameAndARestartClearEverything)
{
    startGame();
    openSome();
    concede(players[1]); // the game is over: clearAll
    ASSERT_FALSE(game->getGameStarted());
    expectEmpty(joinedAs(0));

    for (Server_Player *player : players) {
        player->setReadyStart(true);
    }
    QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    ASSERT_TRUE(game->getGameStarted());
    expectEmpty(joinedAs(0));
}
