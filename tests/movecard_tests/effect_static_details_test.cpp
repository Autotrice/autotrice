/** @file effect_static_details_test.cpp
 *  @brief web#856 C1: effect_static_details has the parts of each effect_statics line, in the same order, and leaves
 *         out the name of a face-down card as the line does. Real Forge scripts, which skip without
 *         FORGE_CARDSFOLDER; the goad and exile cases also run on scripts written here.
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

    /// The @p kind line and its parts do not say @p name, and the card text (where CARDNAME is filled in) is left out.
    void expectHidden(EffectStaticInfo::Kind kind, const char *name)
    {
        std::string text;
        const EffectStaticInfo detail = only(kind, &text);
        EXPECT_EQ(text.find(name), std::string::npos) << text;
        EXPECT_NE(text.find("a face-down card"), std::string::npos) << text;
        EXPECT_EQ(detail.DebugString().find(name), std::string::npos) << detail.DebugString();
        EXPECT_EQ(detail.card_text(), "");
    }

    /// A resolved spell lies in the graveyard, where no command turns a card face down: set the flag directly, to
    /// check the redaction should such a source ever be hidden.
    void expectHiddenSpellSource(Server_Card *source, EffectStaticInfo::Kind kind, const char *name)
    {
        source->setFaceDown(true);
        expectHidden(kind, name);
    }

    /// Player 0 goads every creature of player 1 with @p spell; player 1 then turns theirs face down.
    void goadCase(const QString &spell)
    {
        startGame();
        Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
        cast(players[0], spell);
        const EffectStaticInfo detail = only(EffectStaticInfo::GOAD);
        EXPECT_EQ(detail.source_card_name(), spell.toStdString());
        EXPECT_EQ(detail.source_player_id(), pid(0));
        EXPECT_EQ(detail.subject_player_id(), pid(1));
        EXPECT_EQ(detail.subject_card_id(), bear->getId());
        EXPECT_EQ(detail.subject_card_name(), "Test Bear");
        turnFaceDown(players[1], bear);
        expectHidden(EffectStaticInfo::GOAD, "Test Bear");
    }

    /// Player 0's creature @p source enters and its trigger exiles player 1's bear; returns the source.
    Server_Card *exileWith(const QString &source)
    {
        Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
        const int bearId = bear->getId();
        Server_Card *warden = put(players[0], source, ZoneNames::HAND);
        move(players[0], warden, ZoneNames::HAND, ZoneNames::TABLE);
        Server_Card *offer = offerOn(players[0]);
        if (!offer) {
            ADD_FAILURE() << "no trigger";
            return warden;
        }
        arrow(players[0], offer, bear);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);

        const EffectStaticInfo detail = only(EffectStaticInfo::EXILE_LINK);
        EXPECT_EQ(detail.source_card_name(), source.toStdString());
        EXPECT_EQ(detail.source_card_id(), warden->getId());
        EXPECT_EQ(detail.subject_card_id(), bearId);
        return warden;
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
    expectHiddenSpellSource(source, EffectStaticInfo::STATIC, "Dread Charge");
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
    expectHiddenSpellSource(source, EffectStaticInfo::REPLACEMENT, "Safe Passage");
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
    expectHiddenSpellSource(source, EffectStaticInfo::TRIGGER, "False Cure");
}

TEST_F(EffectStaticDetailsTest, AGoad)
{
    addScript(notice_state_test::kRiot);
    goadCase(QStringLiteral("Test Riot"));
}

TEST_F(EffectStaticDetailsTest, AGoadByTheForgeScript)
{
    if (!addForge("d/disrupt_decorum.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    goadCase(QStringLiteral("Disrupt Decorum"));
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
    turnFaceDown(players[0], returned);
    expectHidden(EffectStaticInfo::END_STEP_DUTY, "Test Bear");
}

TEST_F(EffectStaticDetailsTest, AnExileLink)
{
    if (!addForge("b/banisher_priest.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *priest = exileWith(QStringLiteral("Banisher Priest"));
    EXPECT_EQ(only(EffectStaticInfo::EXILE_LINK).subject_card_name(), "Test Bear");
    turnFaceDown(players[0], priest);
    expectHidden(EffectStaticInfo::EXILE_LINK, "Banisher Priest");
}

TEST_F(EffectStaticDetailsTest, AnExileLinkWithAFaceDownSourceOrExiledCard)
{
    const char *const exile = "Name:%1\nManaCost:1 W W\nTypes:Creature Human\nPT:2/2\n"
                              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                              "Execute$ TrigExile\n"
                              "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                              "ValidTgts$ Creature.OppCtrl | Duration$ UntilHostLeavesPlay\n";
    addScript(QString::fromLatin1(exile).arg(QStringLiteral("Test Warden")));
    startGame();
    Server_Card *warden = exileWith(QStringLiteral("Test Warden"));
    EXPECT_EQ(only(EffectStaticInfo::EXILE_LINK).subject_card_name(), "Test Bear");

    Server_Card *exiled = players[1]->getZones().value(ZoneNames::EXILE)->getCards().value(0);
    ASSERT_NE(exiled, nullptr);
    // A targeted exile with ExileFaceDown$ is refused by the server, and no command turns a card in exile over.
    exiled->setFaceDown(true);
    expectHidden(EffectStaticInfo::EXILE_LINK, "Test Bear");
    exiled->setFaceDown(false);

    turnFaceDown(players[0], warden);
    expectHidden(EffectStaticInfo::EXILE_LINK, "Test Warden");
}
