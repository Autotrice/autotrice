/** @file notice_state_snapshot_test.cpp
 *  @brief web#856 C1: each typed snapshot field, raised through the commands clients send and dropped once the board
 *         or the turn no longer supports it.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"
#include "game/server_turn_service.h"

#include <QCoreApplication>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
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
        addScript(QStringLiteral("Name:Test Draw Three\nManaCost:2 U\nTypes:Sorcery\n"
                                 "A:SP$ Draw | NumCards$ 3\n"));
        addScript(QStringLiteral("Name:Test Win\nManaCost:W\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ You\n"));
        addScript(QStringLiteral("Name:Test Pact Loss\nManaCost:0\nTypes:Sorcery\n"
                                 "A:SP$ LosesGame | UnlessCost$ 3 U U | UnlessPayer$ You | Defined$ You\n"));
        addScript(QStringLiteral("Name:Test Short Saga\nManaCost:W\nTypes:Enchantment Saga\n"
                                 "K:Chapter:1:DBOne\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"));
        addScript(QStringLiteral("Name:Test Commander\nManaCost:W\nTypes:Legendary Creature Human\nPT:2/2\n"));
        addScript(QStringLiteral("Name:Test Tuck Shuffle\nManaCost:2 R\nTypes:Instant\n"
                                 "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library "
                                 "| ValidTgts$ Permanent | Shuffle$ True\n"));
        addScript(QStringLiteral("Name:Test Tuck\nManaCost:2 W\nTypes:Instant\n"
                                 "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library "
                                 "| LibraryPosition$ 0 | ValidTgts$ Permanent\n"));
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

TEST_F(NoticeStateSnapshotTest, AnEmptyLibraryAlertIsClearedByUndoDraw)
{
    startGame();
    const int deckSize = players[1]->getZones().value(ZoneNames::DECK)->getCards().size();
    ASSERT_GT(deckSize, 1);
    GameCommand drawMost;
    drawMost.MutableExtension(Command_DrawCards::ext)->set_number(deckSize - 1);
    ASSERT_EQ(command(players[1], drawMost), Response::RespOk);

    GameCommand drawOver;
    drawOver.MutableExtension(Command_DrawCards::ext)->set_number(3);
    ASSERT_EQ(command(players[1], drawOver), Response::RespOk);
    ASSERT_TRUE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(1)));

    GameCommand undoDraw;
    undoDraw.MutableExtension(Command_UndoDraw::ext);
    ASSERT_EQ(command(players[1], undoDraw), Response::RespOk);
    EXPECT_FALSE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(1)));
}

TEST_F(NoticeStateSnapshotTest, AnEmptyLibraryAlertIsClearedByUndoResolve)
{
    startGame();
    const int deckSize = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    ASSERT_GT(deckSize, 1);
    // Keep one card in the library so Test Draw Three draws the last card and raises EMPTY_LIBRARY.
    Server_Card *spell = put(players[0], QStringLiteral("Test Draw Three"), ZoneNames::HAND);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    while (deck->getCards().size() > 1) {
        move(players[0], deck->getCards().last(), ZoneNames::DECK, ZoneNames::EXILE);
    }
    move(players[0], spell, ZoneNames::HAND, ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_TRUE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(0)));
    undoResolve(players[0]);
    EXPECT_FALSE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(0)));
}

TEST_F(NoticeStateSnapshotTest, AZeroCardEmptyLibraryDrawSurvivesUndoingThePreviousResolve)
{
    startGame();
    cast(players[0], QStringLiteral("Test Bear"));
    Server_CardZone *deck = players[1]->getZones().value(ZoneNames::DECK);
    while (!deck->getCards().isEmpty()) {
        move(players[1], deck->getCards().last(), ZoneNames::DECK, ZoneNames::EXILE);
    }
    // Cast a second Bear on player 0 right before player 1 attempts a 0-card draw (no snapshot entry pushed).
    cast(players[0], QStringLiteral("Test Bear"));
    GameCommand drawEmpty;
    drawEmpty.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(command(players[1], drawEmpty), Response::RespOk);
    ASSERT_TRUE(hasAlert(LethalAlert::EMPTY_LIBRARY, pid(1)));

    undoResolve(players[0]);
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

TEST_F(NoticeStateSnapshotTest, AShuffledLibraryCommanderReturnOmitsPosition)
{
    startGame(true);
    Server_Card *card = commander();
    move(players[0], card, ZoneNames::TABLE, ZoneNames::DECK);
    const Event_GameStateChanged before = joinedAs(0);
    ASSERT_EQ(before.commander_returns_size(), 1);
    ASSERT_TRUE(before.commander_returns(0).has_position());
    EXPECT_EQ(before.commander_returns(0).position(),
              players[0]->getZones().value(ZoneNames::DECK)->getCards().indexOf(card));

    GameCommand shuffle;
    shuffle.MutableExtension(Command_Shuffle::ext)->set_zone_name(ZoneNames::DECK);
    ASSERT_EQ(command(players[0], shuffle), Response::RespOk);

    const Event_GameStateChanged after = joinedAs(0);
    ASSERT_EQ(after.commander_returns_size(), 1);
    EXPECT_EQ(after.commander_returns(0).card_id(), card->getId());
    EXPECT_EQ(after.commander_returns(0).zone_name(), ZoneNames::DECK);
    EXPECT_EQ(after.commander_returns(0).card_name(), "Test Commander");
    EXPECT_FALSE(after.commander_returns(0).has_position());
    EXPECT_EQ(after.commander_returns(0).position(), -1);
    for (const int other : {pid(1), watcherId, judgeId}) {
        EXPECT_EQ(joined(other).commander_returns_size(), 0) << other;
    }
}

TEST_F(NoticeStateSnapshotTest, ASingleSpellMoveAndShuffleOmitsCommanderReturnPosition)
{
    startGame(true);
    Server_Card *card = commander();
    Server_Card *spell = put(players[1], QStringLiteral("Test Tuck Shuffle"), ZoneNames::STACK);
    arrow(players[1], spell, card);
    ASSERT_EQ(resolve(players[1], spell), Response::RespOk);

    // The commander moved into the library and the same resolve shuffled it before sendToGame() recorded the notice.
    const Event_GameStateChanged own = joinedAs(0);
    ASSERT_EQ(own.commander_returns_size(), 1);
    EXPECT_EQ(own.commander_returns(0).card_id(), card->getId());
    EXPECT_EQ(own.commander_returns(0).zone_name(), ZoneNames::DECK);
    EXPECT_EQ(own.commander_returns(0).card_name(), "Test Commander");
    EXPECT_FALSE(own.commander_returns(0).has_position());
    EXPECT_EQ(own.commander_returns(0).position(), -1);
    for (const int other : {pid(1), watcherId, judgeId}) {
        EXPECT_EQ(joined(other).commander_returns_size(), 0) << other;
    }
}

TEST_F(NoticeStateSnapshotTest, ASingleSpellUnshuffledTuckKeepsCommanderReturnPosition)
{
    startGame(true);
    Server_Card *card = commander();
    Server_Card *spell = put(players[1], QStringLiteral("Test Tuck"), ZoneNames::STACK);
    arrow(players[1], spell, card);
    ASSERT_EQ(resolve(players[1], spell), Response::RespOk);

    const Event_GameStateChanged own = joinedAs(0);
    ASSERT_EQ(own.commander_returns_size(), 1);
    ASSERT_TRUE(own.commander_returns(0).has_position());
    EXPECT_EQ(own.commander_returns(0).position(),
              players[0]->getZones().value(ZoneNames::DECK)->getCards().indexOf(card));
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
    // Undoing the final chapter puts it back on the stack, so reconnect must no longer offer to sacrifice the Saga.
    undoResolve(players[0]);
    ASSERT_NE(offerOn(players[0]), nullptr);
    EXPECT_EQ(joinedAs(0).saga_sacrifices_size(), 0);

    ASSERT_EQ(resolve(players[0], offerOn(players[0])), Response::RespOk);
    ASSERT_EQ(joinedAs(0).saga_sacrifices_size(), 1);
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

    undoResolve(players[0]);
    EXPECT_EQ(joinedAs(1).game_end_effects_size(), 0);
}

TEST_F(NoticeStateSnapshotTest, APactLossEffectIsDroppedWhenItsResolveIsUndone)
{
    startGame();
    uis[0]->seen.clear();
    cast(players[0], QStringLiteral("Test Pact Loss"));
    // First prompt (if any) declines to pay UnlessCost; next prompt declines to concede ("Keep playing").
    int answered = 0;
    while (answered < 4) {
        unsigned promptId = 0;
        for (const GameEvent &event : uis[0]->seen) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
            }
        }
        if (promptId == 0) {
            break;
        }
        uis[0]->seen.clear();
        GameCommand decline;
        auto *response = decline.MutableExtension(Command_PromptResponse::ext);
        response->set_prompt_id(promptId);
        response->add_option(1);
        ASSERT_EQ(command(players[0], decline), Response::RespOk);
        ++answered;
    }
    ASSERT_GT(answered, 0);
    QCoreApplication::processEvents();
    const Event_GameStateChanged state = joinedAs(1);
    ASSERT_EQ(state.game_end_effects_size(), 1);
    EXPECT_EQ(state.game_end_effects(0).player_id(), pid(0));
    EXPECT_EQ(state.game_end_effects(0).card_name(), "Test Pact Loss");
    EXPECT_FALSE(state.game_end_effects(0).wins());

    undoResolve(players[0]);
    EXPECT_EQ(joinedAs(1).game_end_effects_size(), 0);
}
