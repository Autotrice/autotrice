/** @file effect_static_details_test.cpp
 *  @brief web#856 C1: effect_static_details has the parts of each effect_statics line, in the same order, and leaves
 *         out the name of a face-down card as the line does. Real Forge scripts.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

namespace
{
class EffectStaticDetailsTest : public notice_state_test::NoticeStateTestBase
{
protected:
    /// The one detail of @p kind, checked against its line.
    EffectStaticInfo only(EffectStaticInfo::Kind kind, std::string *text = nullptr)
    {
        const Event_GameStateChanged state = joinedAs(1);
        EXPECT_EQ(state.effect_static_details_size(), state.effect_statics_size());
        EffectStaticInfo found;
        int count = 0;
        for (int i = 0; i < state.effect_static_details_size(); ++i) {
            if (state.effect_static_details(i).kind() == kind) {
                found = state.effect_static_details(i);
                ++count;
                if (text) {
                    *text = state.effect_statics(i);
                }
            }
        }
        EXPECT_EQ(count, 1) << state.DebugString();
        return found;
    }

    /// With @p card face down, the @p kind line and its parts do not say @p name.
    void expectHiddenWhenFaceDown(Server_Card *card, EffectStaticInfo::Kind kind, const char *name)
    {
        card->setFaceDown(true);
        std::string text;
        const EffectStaticInfo detail = only(kind, &text);
        EXPECT_EQ(text.find(name), std::string::npos) << text;
        EXPECT_NE(text.find("a face-down card"), std::string::npos) << text;
        EXPECT_EQ(detail.DebugString().find(name), std::string::npos) << detail.DebugString();
    }
};
} // namespace

TEST_F(EffectStaticDetailsTest, AStaticFromAResolvedSpell)
{
    if (!addForge("d/dread_charge.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *source = cast(players[0], QStringLiteral("Dread Charge"));
    const EffectStaticInfo detail = only(EffectStaticInfo::STATIC);
    EXPECT_EQ(detail.source_card_name(), "Dread Charge");
    EXPECT_EQ(detail.source_card_id(), source->getId());
    EXPECT_EQ(detail.source_player_id(), pid(0));
    EXPECT_NE(detail.card_text().find("can't be blocked"), std::string::npos);
    expectHiddenWhenFaceDown(source, EffectStaticInfo::STATIC, "Dread Charge");
}

TEST_F(EffectStaticDetailsTest, AReplacement)
{
    if (!addForge("s/safe_passage.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *source = cast(players[0], QStringLiteral("Safe Passage"));
    const EffectStaticInfo detail = only(EffectStaticInfo::REPLACEMENT);
    EXPECT_EQ(detail.source_card_name(), "Safe Passage");
    EXPECT_NE(detail.card_text().find("Prevent all damage"), std::string::npos);
    expectHiddenWhenFaceDown(source, EffectStaticInfo::REPLACEMENT, "Safe Passage");
}

TEST_F(EffectStaticDetailsTest, ATrigger)
{
    if (!addForge("f/false_cure.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *source = cast(players[0], QStringLiteral("False Cure"));
    const EffectStaticInfo detail = only(EffectStaticInfo::TRIGGER);
    EXPECT_EQ(detail.source_card_name(), "False Cure");
    EXPECT_NE(detail.card_text().find("loses 2 life"), std::string::npos);
    expectHiddenWhenFaceDown(source, EffectStaticInfo::TRIGGER, "False Cure");
}

TEST_F(EffectStaticDetailsTest, AGoad)
{
    if (!addForge("d/disrupt_decorum.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    cast(players[0], QStringLiteral("Disrupt Decorum"));
    const EffectStaticInfo detail = only(EffectStaticInfo::GOAD);
    EXPECT_EQ(detail.source_card_name(), "Disrupt Decorum");
    EXPECT_EQ(detail.source_player_id(), pid(0));
    EXPECT_EQ(detail.subject_player_id(), pid(1));
    EXPECT_EQ(detail.subject_card_id(), bear->getId());
    EXPECT_EQ(detail.subject_card_name(), "Test Bear");
}

TEST_F(EffectStaticDetailsTest, AnEndStepDuty)
{
    if (!addForge("s/shallow_grave.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    cast(players[0], QStringLiteral("Shallow Grave"));
    const EffectStaticInfo detail = only(EffectStaticInfo::END_STEP_DUTY);
    EXPECT_EQ(detail.duty_what(), EffectStaticInfo::DUTY_EXILE);
    EXPECT_EQ(detail.duty_when(), EffectStaticInfo::WHEN_NEXT_END_STEP);
    EXPECT_EQ(detail.duty_source(), "Shallow Grave");
    EXPECT_EQ(detail.subject_card_name(), "Test Bear");
    EXPECT_EQ(detail.source_player_id(), pid(0));
    Server_Card *returned = players[0]->getZones().value(ZoneNames::TABLE)->getCards().value(0);
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getId(), bear->getId());
    expectHiddenWhenFaceDown(returned, EffectStaticInfo::END_STEP_DUTY, "Test Bear");
}

TEST_F(EffectStaticDetailsTest, AnExileLink)
{
    if (!addForge("b/banisher_priest.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *priest = put(players[0], QStringLiteral("Banisher Priest"), ZoneNames::HAND);
    move(players[0], priest, ZoneNames::HAND, ZoneNames::TABLE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    arrow(players[0], offer, bear);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);

    const EffectStaticInfo detail = only(EffectStaticInfo::EXILE_LINK);
    EXPECT_EQ(detail.source_card_name(), "Banisher Priest");
    EXPECT_EQ(detail.source_card_id(), priest->getId());
    EXPECT_EQ(detail.subject_card_id(), bearId);
    EXPECT_EQ(detail.subject_card_name(), "Test Bear");

    Server_Card *exiled = nullptr;
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::EXILE)->getCards()) {
        exiled = card;
    }
    ASSERT_NE(exiled, nullptr);
    expectHiddenWhenFaceDown(exiled, EffectStaticInfo::EXILE_LINK, "Test Bear"); // exiled face down
    exiled->setFaceDown(false);
    expectHiddenWhenFaceDown(priest, EffectStaticInfo::EXILE_LINK, "Banisher Priest"); // face-down source
}
