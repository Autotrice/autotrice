/** @file notice_state_snapshot_test.cpp
 *  @brief web#856 C1: each typed snapshot field, raised through the commands clients send and dropped once the board
 *         or the turn no longer supports it.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

#include <QCoreApplication>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>

namespace
{
class NoticeStateSnapshotTest : public notice_state_test::NoticeStateTestBase
{
protected:
    void SetUp() override
    {
        addScript(QStringLiteral("Name:Test Draw Scry\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\n"
                                 "SVar:DBScry:DB$ Scry | ScryNum$ X\n"));
        addScript(QStringLiteral("Name:Test Win\nManaCost:W\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ You\n"));
        addScript(QStringLiteral("Name:Test Short Saga\nManaCost:W\nTypes:Enchantment Saga\n"
                                 "K:Chapter:1:DBOne\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"));
        addScript(QStringLiteral("Name:Test Commander\nManaCost:W\nTypes:Legendary Creature Human\nPT:2/2\n"));
        NoticeStateTestBase::SetUp();
    }

    Server_Card *commander()
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Commander"), ZoneNames::TABLE);
        players[0]->registerCommander(card, nullptr, true);
        return card;
    }

    bool hasAlert(LethalAlert::Reason reason, int playerId)
    {
        const Event_GameStateChanged state = joinedAs(0);
        for (const LethalAlert &alert : state.lethal_alerts()) {
            if (alert.reason() == reason && alert.player_id() == playerId) {
                return true;
            }
        }
        return false;
    }
};
} // namespace

TEST_F(NoticeStateSnapshotTest, ALifeAlertStaysOnlyWhileTrue)
{
    startGame(true); // the server raises the life alert in Commander games only
    const int life = counterId(players[1], QStringLiteral("life"));
    setCounter(players[1], life, 0);
    EXPECT_TRUE(hasAlert(LethalAlert::LIFE, pid(1)));
    setCounter(players[1], life, 5);
    EXPECT_FALSE(hasAlert(LethalAlert::LIFE, pid(1)));
    setCounter(players[1], life, 0);
    concede(players[1]);
    EXPECT_EQ(joinedAs(0).lethal_alerts_size(), 0);
}

TEST_F(NoticeStateSnapshotTest, APoisonAlertStaysOnlyWhileTrue)
{
    startGame();
    const int poison = players[1]->getPoisonCounterId();
    ASSERT_GE(poison, 0);
    setCounter(players[1], poison, 10);
    EXPECT_TRUE(hasAlert(LethalAlert::POISON, pid(1)));
    setCounter(players[1], poison, 9);
    EXPECT_FALSE(hasAlert(LethalAlert::POISON, pid(1)));
}

TEST_F(NoticeStateSnapshotTest, ACommanderDamageAlertStaysOnlyWhileTrue)
{
    startGame(true);
    const int damage = players[1]->getCommanderDamageCounterId(commander());
    ASSERT_GE(damage, 0);
    setCounter(players[1], damage, 21);
    EXPECT_TRUE(hasAlert(LethalAlert::COMMANDER_DAMAGE, pid(1)));
    setCounter(players[1], damage, 20);
    EXPECT_FALSE(hasAlert(LethalAlert::COMMANDER_DAMAGE, pid(1)));
}

TEST_F(NoticeStateSnapshotTest, AnEmptyLibraryDrawIsKept)
{
    startGame();
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(100);
    (void)command(players[1], draw);
    EXPECT_TRUE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(1)));
}

TEST_F(NoticeStateSnapshotTest, ACommanderReturnIsOfferedFromEachZoneToItsOwnerOnly)
{
    startGame(true);
    Server_Card *card = commander();
    const char *from = ZoneNames::TABLE;
    for (const char *zone : {ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::HAND, ZoneNames::DECK}) {
        SCOPED_TRACE(zone);
        move(players[0], card, from, zone);
        const Event_GameStateChanged own = joinedAs(0);
        ASSERT_EQ(own.commander_returns_size(), 1);
        EXPECT_EQ(own.commander_returns(0).card_id(), card->getId());
        EXPECT_EQ(own.commander_returns(0).zone_name(), zone);
        EXPECT_EQ(own.commander_returns(0).card_name(), "Test Commander");
        const auto &cards = players[0]->getZones().value(zone)->getCards();
        EXPECT_EQ(own.commander_returns(0).position(), cards.indexOf(card));
        for (const int other : {pid(1), watcherId, judgeId}) {
            EXPECT_EQ(joined(other).commander_returns_size(), 0) << other;
        }
        if (zone != ZoneNames::DECK) {
            // back to the battlefield for the next zone
            move(players[0], card, zone, ZoneNames::TABLE);
            EXPECT_EQ(joinedAs(0).commander_returns_size(), 0);
        }
    }
}

TEST_F(NoticeStateSnapshotTest, AnUnansweredCommanderReturnLapsesWhenItsOwnersNextTurnStarts)
{
    startGame(true);
    move(players[0], commander(), ZoneNames::TABLE, ZoneNames::GRAVE);
    game->turn().setActivePlayer(pid(1));
    EXPECT_EQ(joinedAs(0).commander_returns_size(), 1);
    game->turn().setActivePlayer(pid(0));
    EXPECT_EQ(joinedAs(0).commander_returns_size(), 0);
}

TEST_F(NoticeStateSnapshotTest, ASagaSacrificeIsOfferedToItsControllerWhileItStays)
{
    startGame();
    Server_Card *saga = put(players[0], QStringLiteral("Test Short Saga"), ZoneNames::HAND);
    move(players[0], saga, ZoneNames::HAND, ZoneNames::TABLE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);

    const Event_GameStateChanged own = joinedAs(0);
    ASSERT_EQ(own.saga_sacrifices_size(), 1);
    EXPECT_EQ(own.saga_sacrifices(0).card_id(), saga->getId());
    EXPECT_EQ(own.saga_sacrifices(0).card_name(), "Test Short Saga");
    EXPECT_EQ(own.saga_sacrifices(0).chapters(), 1);
    for (const int other : {pid(1), watcherId, judgeId}) {
        EXPECT_EQ(joined(other).saga_sacrifices_size(), 0) << other;
    }
    move(players[0], saga, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).saga_sacrifices_size(), 0);
}

TEST_F(NoticeStateSnapshotTest, ThePartialReminderIsDroppedByUndoAndByTheEndOfTheTurn)
{
    startGame();
    cast(players[0], QStringLiteral("Test Draw Scry"));
    const Event_GameStateChanged state = joinedAs(1);
    EXPECT_EQ(state.partial_reminder().card_name(), "Test Draw Scry");
    EXPECT_EQ(state.partial_reminder().player_id(), pid(0));
    EXPECT_FALSE(state.partial_reminder().warning().empty());
    undoResolve(players[0]);
    EXPECT_FALSE(joinedAs(1).has_partial_reminder());

    cast(players[0], QStringLiteral("Test Draw Scry"));
    ASSERT_TRUE(joinedAs(1).has_partial_reminder());
    game->turn().setActivePlayer(pid(1));
    EXPECT_FALSE(joinedAs(1).has_partial_reminder());
}

TEST_F(NoticeStateSnapshotTest, AGameEndEffectIsKept)
{
    startGame();
    uis[1]->seen.clear();
    cast(players[0], QStringLiteral("Test Win"));
    // The other player is asked to concede first; declining leaves the game running.
    unsigned promptId = 0;
    for (const GameEvent &event : uis[1]->seen) {
        if (event.HasExtension(Event_PromptRequest::ext)) {
            promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
        }
    }
    GameCommand decline;
    auto *response = decline.MutableExtension(Command_PromptResponse::ext);
    response->set_prompt_id(promptId);
    response->add_option(1);
    ASSERT_EQ(command(players[1], decline), Response::RespOk);
    QCoreApplication::processEvents();
    const Event_GameStateChanged state = joinedAs(1);
    ASSERT_EQ(state.game_end_effects_size(), 1);
    EXPECT_EQ(state.game_end_effects(0).player_id(), pid(0));
    EXPECT_EQ(state.game_end_effects(0).card_name(), "Test Win");
    EXPECT_TRUE(state.game_end_effects(0).wins());
}
