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
        NoticeStateTestBase::SetUp();
    }

    /// A refusal whose reason names a card, as the resolve path sends it.
    void refuse(int seat, const Server_Card *spell, const char *reason)
    {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
        notice.set_card_id(spell->getId());
        notice.set_card_name(spell->getName().toStdString());
        notice.set_reason(reason);
        GameEventStorage ges;
        game->enqueueRefusal(notice, pid(seat), nullptr, ges, Server_Game::RefusalAbout::Resolve);
        ges.sendToGame(game);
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
    Server_Card *spell = put(players[0], QStringLiteral("Test Kill"), ZoneNames::STACK);
    ASSERT_NE(put(players[1], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    refuse(0, spell, "can't read Test Jailer"); // the actor's own copies are all in the library
    for (const int id : {pid(0), pid(1), watcherId}) {
        EXPECT_FALSE(reasonNames(id, "Test Jailer")) << id;
    }
}

TEST_F(NoticeStateRedactionTest, ARefusalNamingTheActorsHandCardIsReadByTheActorAlone)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Kill"), ZoneNames::STACK);
    ASSERT_NE(put(players[0], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    refuse(0, spell, "can't read Test Jailer");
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
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 2);

    move(players[0], mine, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 1);
    move(players[1], theirs, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
}

TEST_F(NoticeStateRedactionTest, ARefusalIsDroppedOnceTheSpellResolves)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Gain"), ZoneNames::STACK);
    refuse(0, spell, "not yet");
    ASSERT_EQ(joinedAs(0).resolve_refusals_size(), 1);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
}

TEST_F(NoticeStateRedactionTest, AMoveNoticeLeavesNoRefusalOpen)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Kill"), ZoneNames::STACK);
    uis[1]->seen.clear();
    refuse(0, spell, "foretold");
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
    bool flagged = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            flagged = flagged || event.GetExtension(Event_GameLogNotice::ext).move_notice();
        }
    }
    EXPECT_TRUE(flagged);
}

TEST_F(NoticeStateRedactionTest, AGoadedFaceDownCreatureIsNamedNowhere)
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
