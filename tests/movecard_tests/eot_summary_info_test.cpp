/** @file eot_summary_info_test.cpp
 *  @brief web#856 C1: ServerInfo_Card.eot_summary has the parts of eot_buffs.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

namespace
{
class EotSummaryInfoTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Pump\nManaCost:G\nTypes:Instant\n"
                                 "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +1 | KW$ Flying\n"));
        NoticeStateTestBase::SetUp();
    }
};
} // namespace

TEST_F(EotSummaryInfoTest, APumpIsSentTypedBesideItsText)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *pump = put(players[0], QStringLiteral("Test Pump"), ZoneNames::STACK);
    arrow(players[0], pump, bear);
    ASSERT_EQ(resolve(players[0], pump), Response::RespOk);

    ServerInfo_Card info;
    bear->getInfo(&info, false);
    EXPECT_FALSE(info.eot_buffs().empty());
    EXPECT_EQ(info.eot_summary().power_delta(), 2);
    EXPECT_EQ(info.eot_summary().toughness_delta(), 1);
    ASSERT_EQ(info.eot_summary().keywords_size(), 1);
    EXPECT_EQ(info.eot_summary().keywords(0), "Flying");
}
