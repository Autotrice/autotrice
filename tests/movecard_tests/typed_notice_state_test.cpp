/** @file typed_notice_state_test.cpp
 *  @brief web#856 C1: the game state snapshot carries what a client that joins late still has to act on as typed
 *         fields (lethal alerts, offers, refusals, the partial reminder, game end effects), redacted per recipient and
 *         dropped once the board no longer supports it; is_full_state marks full snapshots; and the card fields that
 *         used to be prose only (EOT summary, annotation, exile link, effect lines) are sent typed too.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::ScriptedServer;
using movecard_test::SeenEventsUserInterface;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"pump", "Name:Test Pump\nManaCost:G\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +1 | KW$ Flying\n"},
    {"jailer",
     "Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
     "Duration$ UntilHostLeavesPlay\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Jailer", "main");
        deck.addCard("Test Pump", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The game state snapshots among @p events.
QList<Event_GameStateChanged> statesIn(const QList<GameEvent> &events)
{
    QList<Event_GameStateChanged> states;
    for (const GameEvent &event : events) {
        if (event.HasExtension(Event_GameStateChanged::ext)) {
            states.append(event.GetExtension(Event_GameStateChanged::ext));
        }
    }
    return states;
}

/// The typed notice fields of @p state alone, for comparing two snapshots.
std::string noticeFieldsOf(Event_GameStateChanged state)
{
    Event_GameStateChanged only;
    only.mutable_lethal_alerts()->Swap(state.mutable_lethal_alerts());
    only.mutable_game_end_effects()->Swap(state.mutable_game_end_effects());
    only.mutable_resolve_refusals()->Swap(state.mutable_resolve_refusals());
    only.mutable_commander_returns()->Swap(state.mutable_commander_returns());
    only.mutable_saga_sacrifices()->Swap(state.mutable_saga_sacrifices());
    only.mutable_effect_statics()->Swap(state.mutable_effect_statics());
    only.mutable_effect_static_details()->Swap(state.mutable_effect_static_details());
    if (state.has_partial_reminder()) {
        only.mutable_partial_reminder()->CopyFrom(state.partial_reminder());
    }
    return only.SerializeAsString();
}

class TypedNoticeStateTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, SeenEventsUserInterface, ScriptedServer>
{
protected:
    ServerInfo_User watcherInfo;
    SeenEventsUserInterface *watcher = nullptr; ///< a spectator
    int watcherId = -1;

    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void TearDown() override
    {
        MoveCardTestBase::TearDown();
        delete watcher;
    }

    void startGame()
    {
        ResponseContainer rc(0);
        startSeatedGame({.deck = makeDeck()}, rc);
        watcherInfo.set_name("W");
        watcherInfo.set_user_level(ServerInfo_User::IsRegistered);
        watcher = new SeenEventsUserInterface(&server, watcherInfo);
        game->addPlayer(watcher, rc, GameRoleInfo{.isSpectator = true}, false);
        watcherId = game->getParticipants().lastKey();
    }

    /// What a client gets that joins or reconnects as @p participantId.
    Event_GameStateChanged joined(int participantId)
    {
        ResponseContainer rc(0);
        game->createGameJoinedEvent(game->getParticipants().value(participantId), rc, true);
        for (const auto &[type, item] : rc.getPostResponseQueue()) {
            if (type != ServerMessage::GAME_EVENT_CONTAINER) {
                continue;
            }
            const auto &container = static_cast<const GameEventContainer &>(*item);
            for (const GameEvent &event : container.event_list()) {
                if (event.HasExtension(Event_GameStateChanged::ext)) {
                    return event.GetExtension(Event_GameStateChanged::ext);
                }
            }
        }
        ADD_FAILURE() << "no game state";
        return {};
    }

    Event_GameStateChanged joinedAs(int seat)
    {
        return joined(players[seat]->getPlayerId());
    }

    void notify(Event_GameLogNotice::NoticeType type,
                int playerId,
                int cardId = -1,
                const char *cardName = "",
                const char *reason = "",
                const char *zoneName = "",
                int value = 0)
    {
        Event_GameLogNotice notice;
        notice.set_notice_type(type);
        if (cardId >= 0) {
            notice.set_card_id(cardId);
        }
        notice.set_card_name(cardName);
        notice.set_reason(reason);
        notice.set_zone_name(zoneName);
        notice.set_value(value);
        GameEventStorage ges;
        ges.enqueueGameEvent(notice, playerId);
        ges.sendToGame(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void move(Server_Player *player, const Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(player->getGame());
    }

    static void arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static void resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(player->getGame());
    }
};

} // namespace

TEST_F(TypedNoticeStateTest, ASnapshotIsMarkedFullAndAPartialStateEventIsNot)
{
    startGame();
    EXPECT_TRUE(joinedAs(0).is_full_state());

    uis[0]->seen.clear();
    game->sendGameStateToPlayers();
    auto states = statesIn(uis[0]->seen);
    ASSERT_FALSE(states.isEmpty());
    EXPECT_TRUE(states.last().is_full_state());

    uis[0]->seen.clear();
    game->reverseTurnOrder();
    game->flushRulesState();
    for (const Event_GameStateChanged &state : statesIn(uis[0]->seen)) {
        EXPECT_FALSE(state.is_full_state());
    }
}

TEST_F(TypedNoticeStateTest, LethalAlertsStayOnlyWhileTrue)
{
    startGame();
    const int playerId = players[1]->getPlayerId();
    Server_Counter *life = nullptr;
    for (Server_Counter *counter : players[1]->getCounters()) {
        if (counter->getName() == QLatin1String("life")) {
            life = counter;
        }
    }
    ASSERT_NE(life, nullptr);
    (void)life->setCount(0);
    notify(Event_GameLogNotice::LIFE_LETHAL, playerId);
    notify(Event_GameLogNotice::EMPTY_LIBRARY_DRAW, playerId);

    Event_GameStateChanged state = joinedAs(0);
    ASSERT_EQ(state.lethal_alerts_size(), 2);
    EXPECT_EQ(state.lethal_alerts(0).player_id(), playerId);
    EXPECT_EQ(state.lethal_alerts(0).reason(), LethalAlert::LIFE);
    EXPECT_EQ(state.lethal_alerts(1).reason(), LethalAlert::EMPTY_LIBRARY);

    (void)life->setCount(5);
    EXPECT_EQ(joinedAs(0).lethal_alerts_size(), 1);

    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_EQ(joinedAs(0).lethal_alerts_size(), 0);
}

TEST_F(TypedNoticeStateTest, CommanderAndSagaOffersGoToTheirOwnerWhileTheCardStays)
{
    startGame();
    const int playerId = players[0]->getPlayerId();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *saga = put(players[0], "Test Bear", ZoneNames::TABLE);
    notify(Event_GameLogNotice::COMMANDER_ZONE_CHANGE, playerId, dead->getId(), "Test Bear", "", ZoneNames::GRAVE, 0);
    notify(Event_GameLogNotice::SBA_SAGA_SACRIFICE, playerId, saga->getId(), "Test Bear", "", "", 3);

    const Event_GameStateChanged own = joinedAs(0);
    ASSERT_EQ(own.commander_returns_size(), 1);
    EXPECT_EQ(own.commander_returns(0).card_id(), dead->getId());
    EXPECT_EQ(own.commander_returns(0).zone_name(), ZoneNames::GRAVE);
    EXPECT_EQ(own.commander_returns(0).card_name(), "Test Bear");
    ASSERT_EQ(own.saga_sacrifices_size(), 1);
    EXPECT_EQ(own.saga_sacrifices(0).card_id(), saga->getId());
    EXPECT_EQ(own.saga_sacrifices(0).chapters(), 3);

    for (const int other : {players[1]->getPlayerId(), watcherId}) {
        const Event_GameStateChanged theirs = joined(other);
        EXPECT_EQ(theirs.commander_returns_size(), 0);
        EXPECT_EQ(theirs.saga_sacrifices_size(), 0);
    }

    move(players[0], dead, ZoneNames::GRAVE, ZoneNames::EXILE);
    move(players[0], saga, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(joinedAs(0).commander_returns_size(), 0);
    EXPECT_EQ(joinedAs(0).saga_sacrifices_size(), 0);
}

TEST_F(TypedNoticeStateTest, ARefusalIsRedactedPerRecipientAndDroppedOnceResolved)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pump", ZoneNames::STACK);
    ASSERT_NE(put(players[1], "Test Jailer", ZoneNames::HAND), nullptr);
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    notice.set_card_id(spell->getId());
    notice.set_card_name("Test Pump");
    notice.set_reason("can't read Test Jailer");
    GameEventStorage ges;
    game->enqueueRefusal(notice, players[0]->getPlayerId(), nullptr, ges, Server_Game::RefusalAbout::Resolve);
    ges.sendToGame(game);

    // The card is one the actor's deck has, so the actor reads the reason; nobody else learns it is in a hand.
    // Each copy is what was sent live.
    for (const int id : {players[0]->getPlayerId(), players[1]->getPlayerId(), watcherId}) {
        SCOPED_TRACE(id);
        const Event_GameStateChanged state = joined(id);
        ASSERT_EQ(state.resolve_refusals_size(), 1);
        EXPECT_EQ(state.resolve_refusals(0).card_id(), spell->getId());
        EXPECT_EQ(state.resolve_refusals(0).reason().find("Test Jailer") != std::string::npos,
                  id == players[0]->getPlayerId());
    }

    notify(Event_GameLogNotice::CARD_RESOLVED, players[0]->getPlayerId(), spell->getId(), "Test Pump");
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);
}

TEST_F(TypedNoticeStateTest, AMoveNoticeLeavesNoRefusalOpen)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pump", ZoneNames::STACK);
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    notice.set_card_id(spell->getId());
    notice.set_card_name("Test Pump");
    notice.set_reason("foretold");
    GameEventStorage ges;
    ges.enqueueGameEvent(notice, players[0]->getPlayerId());
    ges.sendToGame(game);
    EXPECT_EQ(joinedAs(0).resolve_refusals_size(), 0);

    bool flagged = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            flagged = flagged || event.GetExtension(Event_GameLogNotice::ext).move_notice();
        }
    }
    EXPECT_TRUE(flagged);
}

TEST_F(TypedNoticeStateTest, ThePartialReminderAndGameEndEffectsAreKeptAndMatchTheStateBroadcast)
{
    startGame();
    const int playerId = players[0]->getPlayerId();
    notify(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, playerId, -1, "Test Pump", "draw a card by hand");
    notify(Event_GameLogNotice::GAME_END_EFFECT, playerId, -1, "Test Bear", "wins");

    const Event_GameStateChanged state = joinedAs(0);
    EXPECT_EQ(state.partial_reminder().card_name(), "Test Pump");
    EXPECT_EQ(state.partial_reminder().warning(), "draw a card by hand");
    ASSERT_EQ(state.game_end_effects_size(), 1);
    EXPECT_TRUE(state.game_end_effects(0).wins());

    // Reconnect parity: a joining client gets what the broadcast carries.
    uis[0]->seen.clear();
    game->sendGameStateToPlayers();
    auto states = statesIn(uis[0]->seen);
    ASSERT_FALSE(states.isEmpty());
    EXPECT_EQ(noticeFieldsOf(states.last()), noticeFieldsOf(joinedAs(0)));

    notify(Event_GameLogNotice::RESOLVE_UNDONE, playerId, -1, "Test Pump");
    EXPECT_FALSE(joinedAs(0).has_partial_reminder());
}

TEST_F(TypedNoticeStateTest, AnEotPumpIsSentTypedBesideItsText)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *pump = put(players[0], "Test Pump", ZoneNames::STACK);
    arrow(players[0], pump, bear);
    resolve(players[0], pump);

    ServerInfo_Card info;
    bear->getInfo(&info, false);
    EXPECT_FALSE(info.eot_buffs().empty());
    EXPECT_EQ(info.eot_summary().power_delta(), 2);
    EXPECT_EQ(info.eot_summary().toughness_delta(), 1);
    ASSERT_EQ(info.eot_summary().keywords_size(), 1);
    EXPECT_EQ(info.eot_summary().keywords(0), "Flying");
}

TEST_F(TypedNoticeStateTest, AnOwnerNoteIsSentAsAPlayerIdAndLeftOutOfTheText)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setAnnotation("Owner: B\nkeep");
    ServerInfo_Card info;
    bear->getInfo(&info, false);
    EXPECT_EQ(info.annotation(), "Owner: B\nkeep");
    EXPECT_EQ(info.owner_player_id(), players[1]->getPlayerId());
    EXPECT_EQ(info.annotation_text(), "keep");

    bear->setAnnotation("keep");
    info.Clear();
    bear->getInfo(&info, false);
    EXPECT_EQ(info.owner_player_id(), -1);
    EXPECT_FALSE(info.has_annotation_text());
}

TEST_F(TypedNoticeStateTest, AnExileLinkIsSentTypedOnTheEventAndOnItsEffectLine)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *jailer = put(players[0], "Test Jailer", ZoneNames::HAND);
    move(players[0], jailer, ZoneNames::HAND, ZoneNames::TABLE);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    arrow(players[0], offer, bear);
    uis[1]->seen.clear();
    resolve(players[0], offer);

    bool linked = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (!event.HasExtension(Event_SetCardAttr::ext)) {
            continue;
        }
        const Event_SetCardAttr &attr = event.GetExtension(Event_SetCardAttr::ext);
        if (attr.attribute() == AttrExiledBy && attr.card_id() == bearId) {
            linked = true;
            EXPECT_EQ(attr.exiled_by_player_id(), players[0]->getPlayerId());
            EXPECT_EQ(attr.exiled_by_card_id(), jailer->getId());
        }
    }
    EXPECT_TRUE(linked);

    const Event_GameStateChanged state = joinedAs(1);
    ASSERT_EQ(state.effect_static_details_size(), state.effect_statics_size());
    bool line = false;
    for (const EffectStaticInfo &detail : state.effect_static_details()) {
        if (detail.kind() == EffectStaticInfo::EXILE_LINK) {
            line = true;
            EXPECT_EQ(detail.source_card_id(), jailer->getId());
            EXPECT_EQ(detail.source_card_name(), "Test Jailer");
            EXPECT_EQ(detail.subject_card_id(), bearId);
        }
    }
    EXPECT_TRUE(line);
}
