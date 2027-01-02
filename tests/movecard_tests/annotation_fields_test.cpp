/** @file annotation_fields_test.cpp
 *  @brief web#856 C1: the parts of an annotation: the "Owner:" note as a player id, the offer count, and the text
 *         without either.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>

namespace
{
class AnnotationFieldsTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Watcher\nManaCost:1 G\nTypes:Enchantment\n"
                                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                 "ValidCard$ Creature.YouCtrl | Execute$ TrigLife\n"
                                 "SVar:TrigLife:DB$ Draw | NumCards$ 1\n"));
        NoticeStateTestBase::SetUp();
    }
};
} // namespace

TEST_F(AnnotationFieldsTest, AnOwnerNoteIsSentAsAPlayerIdAndLeftOutOfTheText)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    bear->setAnnotation(QStringLiteral("Owner: B\nkeep"));
    ServerInfo_Card info;
    bear->getInfo(&info, false);
    EXPECT_EQ(info.annotation(), "Owner: B\nkeep");
    EXPECT_EQ(info.owner_player_id(), pid(1));
    EXPECT_EQ(info.annotation_text(), "keep");

    bear->setAnnotation(QStringLiteral("keep"));
    info.Clear();
    bear->getInfo(&info, false);
    EXPECT_EQ(info.owner_player_id(), -1);
    EXPECT_FALSE(info.has_annotation_text());
}

TEST_F(AnnotationFieldsTest, TheOfferCountIsSentOnTheEventAndTheSnapshot)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Watcher"), ZoneNames::TABLE), nullptr);
    for (int i = 1; i <= 2; ++i) {
        Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        move(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE);
    }
    uis[1]->seen.clear();
    GameCommand merge;
    auto *resolveCmd = merge.MutableExtension(Command_ResolveCard::ext);
    resolveCmd->set_card_id(offerOn(players[0])->getId());
    resolveCmd->set_merge(true);
    ASSERT_EQ(command(players[0], merge), Response::RespOk);

    const Server_Card *offer = offerOn(players[0]);
    bool sent = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (!event.HasExtension(Event_SetCardAttr::ext)) {
            continue;
        }
        const auto &attr = event.GetExtension(Event_SetCardAttr::ext);
        if (attr.attribute() == AttrAnnotation && attr.card_id() == offer->getId() && attr.offer_count() == 2) {
            sent = true;
            EXPECT_EQ(attr.annotation_text().find(" x2"), std::string::npos);
        }
    }
    EXPECT_TRUE(sent);
    ServerInfo_Card info;
    offerOn(players[0])->getInfo(&info, false);
    EXPECT_NE(info.annotation().find(" x2"), std::string::npos);
    EXPECT_EQ(info.annotation_text().find(" x2"), std::string::npos);
}

TEST_F(AnnotationFieldsTest, CreateTokenEmitsOwnerPlayerIdAndOfferCount)
{
    startGame();
    uis[1]->seen.clear();
    GameCommand createCmd;
    auto *token = createCmd.MutableExtension(Command_CreateToken::ext);
    token->set_zone("table");
    token->set_card_name("Test Token");
    token->set_color("g");
    token->set_pt("1/1");
    token->set_annotation("Owner: B\nkeep");
    ASSERT_EQ(command(players[0], createCmd), Response::RespOk);

    ASSERT_NE(put(players[0], QStringLiteral("Test Watcher"), ZoneNames::TABLE), nullptr);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    move(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE);

    bool sawOwned = false;
    bool sawOffer = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (!event.HasExtension(Event_CreateToken::ext)) {
            continue;
        }
        const auto &created = event.GetExtension(Event_CreateToken::ext);
        if (created.card_name() == "Test Token") {
            sawOwned = true;
            EXPECT_EQ(created.owner_player_id(), pid(1));
            EXPECT_FALSE(created.has_offer_count());
        } else if (created.ability_token()) {
            sawOffer = true;
            EXPECT_EQ(created.offer_count(), 1);
            EXPECT_EQ(created.owner_player_id(), -1);
            EXPECT_FALSE(created.has_owner_player_id());
        }
    }
    EXPECT_TRUE(sawOwned);
    EXPECT_TRUE(sawOffer);
}
