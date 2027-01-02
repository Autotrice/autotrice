/** @file notice_state_refusal_test.cpp
 *  @brief web#856 C1: which spell an open refusal is kept on, and who reads it and the partial-resolve reminder.
 *         Card ids are only unique per player, so a refusal about a card elsewhere must never land on a spell.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>

namespace
{
class NoticeStateRefusalTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Blocked\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
                                 "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"));
        addScript(QStringLiteral("Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"));
        addScript(QStringLiteral("Name:Test Ponder\nManaCost:1 U\nTypes:Sorcery\n"
                                 "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\nSVar:DBScry:DB$ Scry | ScryNum$ 2\n"));
        addScript(QStringLiteral("Name:Test Arcane Host\nManaCost:1 U\nTypes:Instant Arcane\n"
                                 "A:SP$ Draw | NumCards$ 1\n"));
        addScript(QStringLiteral("Name:Test Splice Ray\nManaCost:1 R\nTypes:Instant Arcane\nK:Splice:Arcane:1 R\n"
                                 "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"));
        NoticeStateTestBase::SetUp();
    }

    /// Player 1's spell, refused: the refusal every collision below must leave alone.
    Server_Card *refusedSpellOfTheOpponent()
    {
        Server_Card *theirs = put(players[1], QStringLiteral("Test Blocked"), ZoneNames::STACK);
        EXPECT_NE(resolve(players[1], theirs), Response::RespOk);
        return theirs;
    }

    void expectOnlyTheOpponentsRefusal(const Server_Card *theirs, const std::string &reason)
    {
        for (const int id : everyone()) {
            SCOPED_TRACE(id);
            const Event_GameStateChanged state = joined(id);
            ASSERT_EQ(state.resolve_refusals_size(), 1);
            EXPECT_EQ(state.resolve_refusals(0).player_id(), pid(1));
            EXPECT_EQ(state.resolve_refusals(0).card_id(), theirs->getId());
            EXPECT_EQ(state.resolve_refusals(0).reason(), reason);
        }
    }

    std::string openReason()
    {
        const Event_GameStateChanged state = joinedAs(1);
        EXPECT_EQ(state.resolve_refusals_size(), 1);
        return state.resolve_refusals_size() == 1 ? state.resolve_refusals(0).reason() : std::string();
    }

    int refusalNotices() const
    {
        int count = 0;
        for (const GameEvent &event : uis[0]->seen) {
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                ++count;
            }
        }
        return count;
    }

    /// A hand-built refusal, for the shapes no command produces on demand.
    void refuse(int actorId, int cardId, const char *cardName, const char *zoneName)
    {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
        notice.set_card_id(cardId);
        notice.set_card_name(cardName);
        notice.set_zone_name(zoneName);
        notice.set_reason("about another card");
        GameEventStorage ges;
        game->enqueueRefusal(notice, actorId, nullptr, ges, Server_Game::RefusalAbout::Resolve);
        ges.sendToGame(game);
    }

    /// Player 0's Test Ponder, waiting for the scry after its draw.
    Server_Card *pausedPonder()
    {
        Server_Card *spell = put(players[0], QStringLiteral("Test Ponder"), ZoneNames::STACK);
        EXPECT_EQ(resolve(players[0], spell), Response::RespOk);
        EXPECT_NE(game->getPendingResolve(), nullptr);
        return spell;
    }

    void closePrompt(const char *why)
    {
        GameEventStorage ges;
        game->closePrompt(Event_PromptClosed::TIMEOUT, QString::fromLatin1(why), ges);
        ges.sendToGame(game);
    }
};

bool has(const std::string &text, const char *part)
{
    return text.find(part) != std::string::npos;
}
} // namespace

TEST_F(NoticeStateRefusalTest, ATableRefusalNeverLandsOnANamesakeIdOnTheStack)
{
    startGame();
    Server_Card *theirs = refusedSpellOfTheOpponent();
    const std::string reason = openReason();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::TABLE);
    turnFaceDown(players[0], mine);
    ASSERT_EQ(mine->getId(), theirs->getId());

    uis[0]->seen.clear();
    GameCommand cmd;
    auto *flip = cmd.MutableExtension(Command_FlipCard::ext);
    flip->set_zone(ZoneNames::TABLE);
    flip->set_card_id(mine->getId());
    flip->set_face_down(false);
    flip->set_pay_cost(true);
    EXPECT_NE(command(players[0], cmd), Response::RespOk);
    ASSERT_GT(refusalNotices(), 0);
    expectOnlyTheOpponentsRefusal(theirs, reason);
}

TEST_F(NoticeStateRefusalTest, APayToIgnoreRefusalOnAnothersPermanentNeverLandsOnTheActorsSpell)
{
    startGame();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    ASSERT_NE(resolve(players[0], mine), Response::RespOk);
    const std::string reason = openReason();
    // Card ids are unique per player only: the opponent's permanent has the id of the actor's spell.
    Server_Card *theirs = put(players[1], QStringLiteral("Test Blocked"), ZoneNames::TABLE);
    ASSERT_EQ(theirs->getId(), mine->getId());

    uis[0]->seen.clear();
    GameCommand cmd;
    auto *ignore = cmd.MutableExtension(Command_ActivateAbility::ext);
    ignore->set_player_id(pid(1));
    ignore->set_zone(ZoneNames::TABLE);
    ignore->set_card_id(theirs->getId());
    ignore->set_ignore_effect(true);
    EXPECT_NE(command(players[0], cmd), Response::RespOk);
    ASSERT_GT(refusalNotices(), 0);
    EXPECT_EQ(openReason(), reason);
}

TEST_F(NoticeStateRefusalTest, AHandRefusalNeverLandsOnASpellWithTheSameIdAndName)
{
    startGame();
    Server_Card *theirs = refusedSpellOfTheOpponent();
    const std::string reason = openReason();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::HAND);
    ASSERT_EQ(mine->getId(), theirs->getId());

    uis[0]->seen.clear();
    GameCommand cmd;
    auto *cycle = cmd.MutableExtension(Command_ActivateAbility::ext);
    cycle->set_zone(ZoneNames::HAND);
    cycle->set_card_id(mine->getId());
    cycle->set_cycle(true);
    EXPECT_NE(command(players[0], cmd), Response::RespOk);
    ASSERT_GT(refusalNotices(), 0);
    expectOnlyTheOpponentsRefusal(theirs, reason);
}

TEST_F(NoticeStateRefusalTest, AnExileRefusalNeverLandsOnASpell)
{
    startGame();
    Server_Card *theirs = refusedSpellOfTheOpponent();
    const std::string reason = openReason();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::EXILE);
    ASSERT_EQ(mine->getId(), theirs->getId());
    refuse(pid(0), mine->getId(), "Test Blocked", ZoneNames::EXILE);
    refuse(pid(0), mine->getId(), "Test Blocked", "");
    expectOnlyTheOpponentsRefusal(theirs, reason);
}

TEST_F(NoticeStateRefusalTest, ARefusalForASpellThatLeftTheStackLandsNowhere)
{
    startGame();
    Server_Card *theirs = refusedSpellOfTheOpponent();
    const std::string reason = openReason();
    Server_Card *mine = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    ASSERT_EQ(mine->getId(), theirs->getId());
    move(players[0], mine, ZoneNames::STACK, ZoneNames::GRAVE);
    refuse(pid(0), theirs->getId(), "Test Blocked", "");
    expectOnlyTheOpponentsRefusal(theirs, reason);
}

TEST_F(NoticeStateRefusalTest, ARefusalIsClearedWhenTheSpellLeavesTheStack)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    ASSERT_NE(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(joinedAs(0).resolve_refusals_size(), 1);

    // Leaving the stack clears the refusal even if the card later returns with the same id (e.g. flashback).
    move(players[0], spell, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
    move(players[0], spell, ZoneNames::GRAVE, ZoneNames::STACK);
    for (const int id : everyone()) {
        EXPECT_EQ(joined(id).resolve_refusals_size(), 0) << id;
    }
}

TEST_F(NoticeStateRefusalTest, ANamesakeIdAloneIsNoMatch)
{
    startGame();
    Server_Card *theirs = refusedSpellOfTheOpponent();
    const std::string reason = openReason();
    // Neither the actor nor the name is the spell's.
    refuse(watcherId, theirs->getId(), "Test Jailer", "");
    expectOnlyTheOpponentsRefusal(theirs, reason);
}

TEST_F(NoticeStateRefusalTest, ACancelledSpliceOfferIsKeptForTheCaster)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Splice Ray"), ZoneNames::HAND), nullptr);
    Server_Card *host = put(players[0], QStringLiteral("Test Arcane Host"), ZoneNames::HAND);
    uis[0]->seen.clear();
    move(players[0], host, ZoneNames::HAND, ZoneNames::STACK);
    int promptId = -1;
    for (const GameEvent &event : uis[0]->seen) {
        if (event.HasExtension(Event_PromptRequest::ext)) {
            promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
        }
    }
    ASSERT_GE(promptId, 0);
    GameCommand cmd;
    auto *cancel = cmd.MutableExtension(Command_PromptResponse::ext);
    cancel->set_prompt_id(promptId);
    cancel->set_cancel(true);
    ASSERT_EQ(command(players[0], cmd), Response::RespOk);

    const Event_GameStateChanged mine = joinedAs(0);
    ASSERT_EQ(mine.resolve_refusals_size(), 1);
    EXPECT_EQ(mine.resolve_refusals(0).card_name(), "Test Arcane Host");
    EXPECT_EQ(mine.resolve_refusals(0).player_id(), pid(0));
    EXPECT_EQ(mine.resolve_refusals(0).reason(), "cancelled");
    EXPECT_EQ(joinedAs(1).resolve_refusals_size(), 0);
    EXPECT_EQ(joined(watcherId).resolve_refusals_size(), 0);
}

TEST_F(NoticeStateRefusalTest, APausedResolveThatTimesOutKeepsItsRefusal)
{
    startGame();
    const Server_Card *spell = pausedPonder();
    closePrompt("nobody answered in time");
    for (const int id : everyone()) {
        SCOPED_TRACE(id);
        const Event_GameStateChanged state = joined(id);
        ASSERT_EQ(state.resolve_refusals_size(), 1);
        EXPECT_EQ(state.resolve_refusals(0).card_id(), spell->getId());
        EXPECT_EQ(state.resolve_refusals(0).player_id(), pid(0));
        EXPECT_TRUE(state.has_partial_reminder());
    }
}

TEST_F(NoticeStateRefusalTest, ASplitPartialReminderKeepsTheFullCopyForItsReaderAndUndoClearsBoth)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    pausedPonder();
    closePrompt("can't read Test Jailer");
    EXPECT_TRUE(has(joinedAs(0).partial_reminder().warning(), "Test Jailer"));
    for (const int id : {pid(1), watcherId}) {
        SCOPED_TRACE(id);
        const Event_GameStateChanged state = joined(id);
        ASSERT_TRUE(state.has_partial_reminder());
        EXPECT_FALSE(has(state.partial_reminder().warning(), "Test Jailer"));
        EXPECT_EQ(state.partial_reminder().player_id(), pid(0));
    }
    undoResolve(players[0]);
    for (const int id : everyone()) {
        EXPECT_FALSE(joined(id).has_partial_reminder()) << id;
    }
}

TEST_F(NoticeStateRefusalTest, AnUndoByAnotherPlayerDropsTheCastersReminder)
{
    startGame();
    pausedPonder();
    closePrompt("nobody answered in time");
    ASSERT_TRUE(joinedAs(0).has_partial_reminder());

    GameCommand ask;
    ask.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(command(players[1], ask), Response::RespOk);
    ASSERT_TRUE(joinedAs(0).has_partial_reminder()); // the caster has not agreed yet
    GameCommand agree;
    agree.MutableExtension(Command_RewindVote::ext)->set_vote(Command_RewindVote::APPROVE);
    ASSERT_EQ(command(players[0], agree), Response::RespOk);
    for (const int id : everyone()) {
        EXPECT_FALSE(joined(id).has_partial_reminder()) << id;
    }
}

TEST_F(NoticeStateRefusalTest, AKeyframeRewindDropsAReminderFromAnyEntryItTakesBack)
{
    startGame();
    const int life = counterId(players[0], QStringLiteral("life"));
    setCounter(players[0], life, 19);
    const int first = game->lastUndoEntry().id;
    setCounter(players[0], life, 18);

    // A warning from a later entry than the one the rewind goes back to.
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    notice.set_card_name("Test Ponder");
    notice.set_reason("do the rest by hand");
    GameEventStorage ges;
    ges.enqueueGameEvent(notice, pid(0));
    ges.sendToGame(game);

    // Taking back only an older entry than the warning's is no reason to drop it; the newest entry is the warning's.
    setCounter(players[0], life, 17);
    undoResolve(players[0]);
    ASSERT_TRUE(joinedAs(0).has_partial_reminder());

    uis[0]->seen.clear();
    GameCommand rewind;
    rewind.MutableExtension(Command_UndoResolve::ext)->set_to_record_id(first);
    ASSERT_EQ(command(players[0], rewind), Response::RespOk);
    int undoNotices = 0;
    for (const GameEvent &event : uis[0]->seen) {
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_UNDONE) {
            ++undoNotices;
        }
    }
    ASSERT_EQ(undoNotices, 1); // one keyframe restore, not one step per entry
    EXPECT_FALSE(joinedAs(0).has_partial_reminder());
}

TEST_F(NoticeStateRefusalTest, ARefusalToAResponderWhoIsNotTheCasterIsStillReadRedactedByTheOthers)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Jailer"), ZoneNames::HAND), nullptr);
    const Server_Card *spell = put(players[0], QStringLiteral("Test Blocked"), ZoneNames::STACK);
    PendingResolve pending;
    pending.casterId = pid(0);
    pending.responderId = pid(1);
    pending.cardId = spell->getId();
    pending.cardName = spell->getName();
    GameEventStorage open;
    game->openPrompt(pending, open);
    open.sendToGame(game);
    closePrompt("can't read Test Jailer");

    const Event_GameStateChanged asked = joinedAs(1);
    ASSERT_EQ(asked.resolve_refusals_size(), 1);
    EXPECT_TRUE(has(asked.resolve_refusals(0).reason(), "Test Jailer"));
    for (const int id : {pid(0), watcherId}) {
        SCOPED_TRACE(id);
        const Event_GameStateChanged state = joined(id);
        ASSERT_EQ(state.resolve_refusals_size(), 1);
        EXPECT_FALSE(has(state.resolve_refusals(0).reason(), "Test Jailer"));
        EXPECT_EQ(state.resolve_refusals(0).player_id(), pid(0));
    }
}
