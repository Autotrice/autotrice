/** @file choose_direction_test.cpp
 *  @brief CHOOSE-DIRECTION and GAINCONTROL-DIRECTION: the support checks, the left/right pick, each player gaining
 *         the next player's matching permanents (attachments stay attached), and undo. GAINCONTROL-OWNER:
 *         `ChangeController$ CardOwner` gives them back. Made-up cards.
 *  @ingroup Tests
 */

#include "choose_direction_fixture.h"

namespace
{

TEST_F(ChooseDirectionTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // CHOOSE-DIRECTION: only a choice the next link reads is automated.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | SubAbility$ DBControl")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection")).contains("choosedirection:unused"));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChooseDirection | Defined$ TriggeredPlayer"))
                    .contains("choosedirection:defined"));
    const QString mass = "DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                         "ChangeController$ NextPlayerInChosenDirection";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(mass)), QStringList{});
    // The reason names the API (#1878).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(mass + " | Untap$ True")).contains("param:GainControlVariant.Untap"));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControlVariant | AllValid$ Creature | "
                                                       "ChangeController$ ChooseNextPlayerInChosenDirection"))
                     .isEmpty());
}

TEST_F(ChooseDirectionTest, LeftGivesEachPlayerTheNextPlayersPermanentsAndUndoReturnsThem)
{
    startGame();
    Server_Card *bears[3];
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    resolveDirection(0);
    EXPECT_TRUE(controls(players[0], bears[1]));
    EXPECT_TRUE(controls(players[1], bears[2]));
    EXPECT_TRUE(controls(players[2], bears[0]));
    EXPECT_TRUE(controls(players[1], land));
    EXPECT_FALSE(game->isTurnOrderReversed());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(controls(players[i], bears[i])) << i;
    }
}

TEST_F(ChooseDirectionTest, RightGoesTheOtherWayAndAttachmentsStayAttached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);

    resolveDirection(1);
    EXPECT_TRUE(controls(players[2], bear));
    EXPECT_TRUE(controls(players[2], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[1], blade));
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(ChooseDirectionTest, CardOwnerGivesCreaturesBackAndKeepsAttachmentsAndUndoRetakesThem)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "DB$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner")),
              QStringList{});
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = put(players[1], "Test Blade", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(blade->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    resolveDirection(0);
    ASSERT_TRUE(controls(players[0], bear));
    ASSERT_TRUE(controls(players[2], own));

    Server_Card *spell = put(players[0], "Test Homecoming", ZoneNames::STACK);
    GameEventStorage home;
    ASSERT_EQ(resolve(players[0], spell, home), Response::RespOk) << refusalOf(home).toStdString();
    EXPECT_TRUE(controls(players[1], bear));
    EXPECT_TRUE(controls(players[0], own));
    EXPECT_TRUE(controls(players[0], blade)); // not a creature: stays where it went
    EXPECT_EQ(blade->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], bear));
    EXPECT_TRUE(controls(players[2], own));
    EXPECT_EQ(blade->getParentCard(), bear);
}

} // namespace
