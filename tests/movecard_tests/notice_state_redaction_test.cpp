/** @file notice_state_redaction_test.cpp
 *  @brief web#856 C1: what each recipient may read of the typed state: refusals redacted as their notices were, and no
 *         face-down card named in an effect line, live or on reconnect.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

namespace
{
class NoticeStateRedactionTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Kill\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"));
        addScript(QStringLiteral("Name:Test Blocked\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
                                 "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"));
        addScript(QStringLiteral("Name:Test Gain\nManaCost:W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"));
        addScript(QStringLiteral("Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"));
        addScript(QStringLiteral("Name:Test Probe\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ Test Jailer\n"));
        NoticeStateTestBase::SetUp();
    }

    /// Resolves a spell of @p seat whose script names a player the server does not know; the reason quotes the words.
    void refusedProbe(int seat)
    {
        Server_Card *spell = put(players[seat], QStringLiteral("Test Probe"), ZoneNames::STACK);
        ASSERT_NE(resolve(players[seat], spell), Response::RespOk);
    }

    bool reasonNames(int participantId, const char *name)
    {
        const Event_GameStateChanged state = joined(participantId);
        EXPECT_EQ(state.resolve_refusals_size(), 1) << participantId;
        return state.resolve_refusals_size() == 1 && state.resolve_refusals(0).reason().find(name) != std::string::npos;
    }

    /// Checks no live broadcast and no reconnect snapshot names @p name in an effect line or its parts.
    void expectUnnamed(const char *name)
    {
        for (const int id : everyone()) {
            SCOPED_TRACE(id);
            for (const Event_GameStateChanged &state : {live(id), joined(id)}) {
                ASSERT_GT(state.effect_statics_size(), 0);
                ASSERT_EQ(state.effect_static_details_size(), state.effect_statics_size());
                const std::string text = notice_state_test::effectTextOf(state);
                EXPECT_EQ(text.find(name), std::string::npos) << text;
            }
        }
    }
};
} // namespace

TEST_F(NoticeStateRedactionTest, ACardHiddenInAnOpponentsHandIsNamedToNobodyInAMirrorMatch)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    refusedProbe(0); // the actor's own copies are all in the library
    // The actor has not seen the card, so their copy is redacted too, and a judge reads the actor's copy.
    for (const int id : everyone()) {
        EXPECT_FALSE(reasonNames(id, "Test Jailer")) << id;
    }
}

TEST_F(NoticeStateRedactionTest, ARefusalNamingTheActorsHandCardIsReadByTheActorAlone)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    refusedProbe(0);
    EXPECT_TRUE(reasonNames(pid(0), "Test Jailer"));
    EXPECT_FALSE(reasonNames(pid(1), "Test Jailer"));
    EXPECT_FALSE(reasonNames(watcherId, "Test Jailer"));
    EXPECT_TRUE(reasonNames(judgeId, "Test Jailer"));
}

TEST_F(NoticeStateRedactionTest, RefusalsOfTwoPlayersWithTheSameCardIdAreKeptApart)
{
    startGame();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    Server_Card *theirs = put(players[1], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    ASSERT_EQ(mine->getId(), theirs->getId());
    EXPECT_NE(resolve(players[0], mine), Response::RespOk); // the server can't work out X: refused
    EXPECT_NE(resolve(players[1], theirs), Response::RespOk);
    const Event_GameStateChanged both = joinedAs(0);
    ASSERT_EQ(both.resolve_refusals_size(), 2);
    EXPECT_EQ(both.resolve_refusals(0).player_id(), pid(0));
    EXPECT_EQ(both.resolve_refusals(1).player_id(), pid(1));

    move(players[0], mine, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 1);
    move(players[1], theirs, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
}

TEST_F(NoticeStateRedactionTest, ARefusalIsDroppedOnceTheSpellResolves)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Kill"), ZoneNames::STACK);
    ASSERT_NE(resolve(players[0], spell), Response::RespOk); // no target yet
    ASSERT_EQ(joinedAs(0).resolve_refusals_size(), 1);
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    arrow(players[0], spell, bear);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
}

TEST_F(NoticeStateRedactionTest, AMoveNoticeLeavesNoRefusalOpen)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Kill"), ZoneNames::HAND);
    uis[0]->seen.clear();
    GameCommand cmd;
    auto *foretell = cmd.MutableExtension(Command_MoveCard::ext);
    foretell->set_start_player_id(pid(0));
    foretell->set_start_zone(ZoneNames::HAND);
    CardToMove *one = foretell->mutable_cards_to_move()->add_card();
    one->set_card_id(card->getId());
    one->set_face_down(true);
    foretell->set_target_player_id(pid(0));
    foretell->set_target_zone(ZoneNames::EXILE);
    foretell->set_intent(Command_MoveCard::INTENT_FORETELL);
    EXPECT_NE(command(players[0], cmd), Response::RespOk);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
    bool flagged = false;
    for (const GameEvent &event : uis[0]->seen) {
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            flagged = flagged || event.GetExtension(Event_GameLogNotice::ext).move_notice();
        }
    }
    EXPECT_TRUE(flagged);
}

TEST_F(NoticeStateRedactionTest, AGoadedFaceDownCreatureIsNamedNowhere)
{
    addScript(notice_state_test::kRiot);
    startGame();
    Server_Card *morph = put(players[1], QStringLiteral("Test Jailer"), ZoneNames::HAND);
    move(players[1], morph, ZoneNames::HAND, ZoneNames::TABLE, true);
    ASSERT_TRUE(morph->getFaceDown());
    cast(players[0], QStringLiteral("Test Riot"));
    ASSERT_GT(joinedAs(0).effect_static_details_size(), 0);
    expectUnnamed("Test Jailer");
}

TEST_F(NoticeStateRedactionTest, AGoadedFaceDownCreatureIsNamedNowhereByTheForgeScript)
{
    if (!addForge("d/disrupt_decorum.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *morph = put(players[1], QStringLiteral("Test Jailer"), ZoneNames::HAND);
    move(players[1], morph, ZoneNames::HAND, ZoneNames::TABLE, true);
    ASSERT_TRUE(morph->getFaceDown());
    cast(players[0], QStringLiteral("Disrupt Decorum"));
    expectUnnamed("Test Jailer");
}
