/** @file game_state_snapshot_test.cpp
 *  @brief GameStateSnapshot captures a whole game, restore() puts it back in place, and a diff of two
 *  snapshots applied to the later state gives the earlier one. Prints sizes of a card, a snapshot and a delta.
 */

#include "../support/sanitizer.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/game_state_rules.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <vector>

#ifdef _WIN32
#include <windows.h>
// psapi
#include <psapi.h>
#else
#include <malloc.h>
#endif

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace gamestate;

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

/// Bytes the process holds privately; a change over many allocations measures their heap cost.
size_t heapBytes()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                            sizeof(counters));
    return counters.PrivateUsage;
#else
    const struct mallinfo2 info = mallinfo2();
    return info.uordblks + info.hblkhd;
#endif
}

class GameStateSnapshotTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, FakeServer>
{
protected:
    void SetUp() override
    {
        MoveCardTestBase::SetUp();
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        DeckList deck;
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    Server_Card *put(Server_Player *player, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        CardToMove move;
        move.set_card_id(0); // the library addresses cards by position
        GameEventStorage ges;
        Server_CardZone *zone = player->getZones().value(to);
        EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, 0, 0), Response::RespOk);
        return zone->getCards().last();
    }

    void moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, card->getZone(), {&move}, player->getZones().value(to), 0, 0),
                  Response::RespOk);
    }

    void tap(Server_Player *player, Server_Card *card)
    {
        GameEventStorage ges;
        player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                                  QStringLiteral("1"));
    }

    void counter(Server_Player *player, Server_Card *card, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_id(0);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    void attach(Server_Player *player, Server_Card *card, Server_Card *to)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    Server_Card *makeToken(Server_Player *player)
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name("Soldier");
        cmd.set_pt("1/1");
        cmd.set_destroy_on_zone_change(true);
        cmd.set_x(2);
        cmd.set_y(1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (c->getName() == "Soldier") {
                return c;
            }
        }
        return nullptr;
    }

    /// A token that transforms @p target: the target leaves its zone and is stashed behind the token.
    Server_Card *transformInto(Server_Player *player, Server_Card *target)
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name("Shapeshifter");
        cmd.set_pt("2/2");
        cmd.set_destroy_on_zone_change(true);
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        cmd.set_target_mode(Command_CreateToken::TRANSFORM_INTO);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (c->getName() == "Shapeshifter") {
                return c;
            }
        }
        return nullptr;
    }

    /// The game destroying a card without first taking its stash out (as removeCardFromGameZone does).
    void destroyKeepingStash(Server_Card *card)
    {
        card->getZone()->removeCard(card);
        SnapshotRegistry::retire(game, card);
    }

    /// Carries out pending deleteLater calls (needs a QCoreApplication).
    static void flushDeletes()
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void setLife(Server_Player *player, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(0);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    /// A new named player counter; returns its id (newCounterId is max+1, so a deleted id is handed out again).
    int addCounter(Server_Player *player, const QString &name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name.toStdString());
        cmd.mutable_counter_color()->set_r(10);
        cmd.mutable_counter_color()->set_g(20);
        cmd.mutable_counter_color()->set_b(30);
        cmd.set_radius(20);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        int id = -1;
        for (auto it = player->getCounters().constBegin(); it != player->getCounters().constEnd(); ++it) {
            if (it.value()->getName() == name) {
                id = it.key();
            }
        }
        EXPECT_GE(id, 0);
        return id;
    }

    void deleteCounter(Server_Player *player, int id)
    {
        Command_DelCounter cmd;
        cmd.set_counter_id(id);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdDelCounter(cmd, rc, ges), Response::RespOk);
    }

    /// A held snapshot: the registry keeps the cards it names alive for the test.
    GameStateSnapshot &hold(GameStateSnapshot &snapshot)
    {
        game->snapshotRegistry().hold(&snapshot, snapshot.referencedCards());
        return snapshot;
    }

    /// Which parts of two snapshots differ, for failure messages.
    static std::string why(const GameStateSnapshot &a, const GameStateSnapshot &b)
    {
        QStringList parts;
        if (!(a.game == b.game)) {
            parts << "game";
        }
        if (a.rules && b.rules) {
            parts << differingRuleGroups(*a.rules, *b.rules);
        }
        if (a.zones != b.zones) {
            parts << "zones";
        }
        return parts.join(',').toStdString();
    }

    /// Runs @p change and checks that restore() and diff + apply() take the game back and forward again, and
    /// returns the delta (held by the registry) so a test can check which part of it changed.
    GameStateDelta &roundTrip(const std::function<void()> &change, const char *what)
    {
        deltas.push_back(std::make_unique<GameStateDelta>());
        GameStateDelta &out = *deltas.back();
        snapshots.push_back(std::make_unique<GameStateSnapshot>(GameStateSnapshot::capture(game)));
        GameStateSnapshot &before = hold(*snapshots.back());
        change();
        snapshots.push_back(std::make_unique<GameStateSnapshot>(GameStateSnapshot::capture(game)));
        GameStateSnapshot &after = hold(*snapshots.back());
        EXPECT_FALSE(before.sameAs(after)) << what;
        out = GameStateDelta::diff(before, after);
        game->snapshotRegistry().hold(&out, out.referencedCards());
        EXPECT_FALSE(out.isEmpty()) << what;

        // restore equals capture, back and forth
        EXPECT_TRUE(before.restore(game)) << what;
        EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)))
            << what << " (restore to before) " << why(before, GameStateSnapshot::capture(game));
        EXPECT_TRUE(after.restore(game)) << what;
        EXPECT_TRUE(after.sameAs(GameStateSnapshot::capture(game))) << what << " (restore to after)";
        // diff plus apply equals capture
        EXPECT_TRUE(out.apply(game)) << what;
        const GameStateSnapshot again = GameStateSnapshot::capture(game);
        EXPECT_TRUE(before.sameAs(again)) << what << " (apply)";
        if (before.rules && again.rules) {
            EXPECT_EQ(differingRuleGroups(*before.rules, *again.rules).join(',').toStdString(), "") << what;
        }
        EXPECT_TRUE(GameStateDelta::diff(before, again).isEmpty()) << what;
        return out;
    }

    std::vector<std::unique_ptr<GameStateSnapshot>> snapshots;
    std::vector<std::unique_ptr<GameStateDelta>> deltas;

    /// A play with the main kinds of change; leaves the token destroyed and returns it.
    Server_Card *mutate(Server_Card *&token)
    {
        Server_Card *land = put(players[0], ZoneNames::TABLE);
        Server_Card *aura = put(players[0], ZoneNames::TABLE);
        tap(players[0], land);
        counter(players[0], land, 3);
        attach(players[0], aura, land);
        setLife(players[1], 33);
        moveTo(players[1], put(players[1], ZoneNames::HAND), ZoneNames::GRAVE);
        token = makeToken(players[0]);
        return land;
    }
};

} // namespace

TEST_F(GameStateSnapshotTest, RestoreEqualsCaptureAfterManyKindsOfChange)
{
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    const QStringList dumpBefore = gamedump::dumpState(game);

    Server_Card *extra = put(players[0], ZoneNames::TABLE);
    tap(players[0], land);
    counter(players[0], land, 3);
    attach(players[0], extra, land);
    setLife(players[1], 33);
    moveTo(players[0], token, ZoneNames::GRAVE); // destroy_on_zone_change: the token is destroyed
    put(players[1], ZoneNames::HAND);
    ASSERT_NE(gamedump::dumpState(game), dumpBefore);
    EXPECT_FALSE(before.sameAs(GameStateSnapshot::capture(game)));

    ASSERT_TRUE(before.restore(game));
    EXPECT_EQ(gamedump::firstDifference(dumpBefore, gamedump::dumpState(game)).toStdString(), "");
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(token->getId()), token);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(extra->getZone(), players[0]->getZones().value(ZoneNames::DECK));
}

TEST_F(GameStateSnapshotTest, DiffThenApplyEqualsCapture)
{
    Server_Card *token = nullptr;
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    const QStringList dumpBefore = gamedump::dumpState(game);

    Server_Card *extra = put(players[0], ZoneNames::TABLE);
    tap(players[0], land);
    counter(players[0], land, 2);
    attach(players[0], extra, land);
    setLife(players[0], 12);
    token = makeToken(players[0]);
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    hold(after);

    GameStateDelta delta = GameStateDelta::diff(before, after);
    EXPECT_FALSE(delta.isEmpty());
    EXPECT_TRUE(delta.added.contains(token));
    game->snapshotRegistry().hold(&delta, delta.referencedCards());
    ASSERT_TRUE(delta.apply(game));
    EXPECT_EQ(gamedump::firstDifference(dumpBefore, gamedump::dumpState(game)).toStdString(), "");
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));

    // A diff of equal snapshots is empty.
    EXPECT_TRUE(GameStateDelta::diff(before, GameStateSnapshot::capture(game)).isEmpty());
}

TEST(CombatAttackSame, DeclineBandingAndDeclaredBlockersAreCompared)
{
    CombatAttack a;
    a.attackerPlayerId = 0;
    a.attackerCardId = 1;
    a.defenderPlayerId = 1;
    CombatAttack b = a;
    EXPECT_TRUE(gamestate::rsame(a, b));

    b.declineBanding = true;
    EXPECT_FALSE(gamestate::rsame(a, b));

    b = a;
    b.declaredBlockers.append({1, 2});
    EXPECT_FALSE(gamestate::rsame(a, b));
}

TEST_F(GameStateSnapshotTest, TwoCapturesOfAnIdleGameAreTheSame)
{
    const GameStateSnapshot a = GameStateSnapshot::capture(game);
    const GameStateSnapshot b = GameStateSnapshot::capture(game);
    EXPECT_EQ(differingRuleGroups(*a.rules, *b.rules).join(',').toStdString(), "");
    EXPECT_TRUE(a.game == b.game);
    EXPECT_TRUE(a.sameAs(b));
}

TEST_F(GameStateSnapshotTest, PhaseAndStepRoundTrip)
{
    game->turn().setActivePhase(2);
    GameStateDelta &delta = roundTrip([&] { game->turn().setActivePhase(5); }, "phase");
    ASSERT_TRUE(delta.game.has_value());
    EXPECT_EQ(delta.game->activePhase, 2);
}

TEST_F(GameStateSnapshotTest, ActivePlayerAndTurnRoundTrip)
{
    game->turn().setActivePlayer(0);
    GameStateDelta &delta = roundTrip([&] { game->turn().nextTurn(); }, "next turn");
    ASSERT_TRUE(delta.game.has_value());
    EXPECT_EQ(delta.game->activePlayer, 0);
    roundTrip([&] { game->turn().setActivePlayer(1 - game->turn().getActivePlayer()); }, "active player");
}

TEST_F(GameStateSnapshotTest, StackOrderAndSlotRoundTrip)
{
    Server_Card *first = put(players[0], ZoneNames::HAND);
    Server_Card *second = put(players[1], ZoneNames::HAND);
    // a round trip ends back at its "before", so the first cast is made outside it
    GameStateDelta &cast = roundTrip(
        [&] {
            moveTo(players[0], first, ZoneNames::STACK);
            EXPECT_EQ(game->stack().getStackOrder().size(), 1);
        },
        "cast");
    ASSERT_TRUE(cast.rules && cast.rules->stack);
    EXPECT_FALSE(cast.rules->effects);
    moveTo(players[0], first, ZoneNames::STACK);
    roundTrip([&] { moveTo(players[1], second, ZoneNames::STACK); }, "second cast");
    EXPECT_EQ(game->stack().getStackOrder().size(), 1);
    moveTo(players[1], second, ZoneNames::STACK);
    ASSERT_EQ(game->stack().getStackOrder().size(), 2);
    GameStateDelta &slot =
        roundTrip([&] { game->stack().setStackSlot(players[1]->getPlayerId(), second->getId(), 0); }, "stack slot");
    ASSERT_TRUE(slot.rules && slot.rules->stack);
    EXPECT_FALSE(slot.rules->effects);
}

TEST_F(GameStateSnapshotTest, ContinuousEffectAndUntilEndOfTurnBuffRoundTrip)
{
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    GameStateDelta &effect = roundTrip(
        [&] {
            EffectStatic entry;
            entry.controllerId = 0;
            entry.sourcePlayerId = 0;
            entry.sourceCardId = land->getId();
            entry.statics << "StaticsA";
            game->addEffectStatic(entry);
        },
        "effect static");
    ASSERT_TRUE(effect.rules && effect.rules->effects);
    GameStateDelta &buff = roundTrip(
        [&] {
            EndOfTurnBuff b;
            b.targetPlayerId = 0;
            b.targetCardId = land->getId();
            b.addPower = 2;
            b.addToughness = 2;
            b.addKeywords << "Haste";
            effecthandlers::addBuffsRecordedByCaller(game, {b});
        },
        "until end of turn buff");
    ASSERT_TRUE(buff.rules && buff.rules->effects);
}

TEST_F(GameStateSnapshotTest, EndStepDutyConditionIsSeenAndRestored)
{
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    EndStepDuty duty;
    duty.playerId = 0;
    duty.cardId = land->getId();
    duty.setCard(land);
    game->addEndStepDuty(duty);
    const EndStepDuty base = game->getEndStepDuties().first();
    // two duties that differ in one condition field only are not the same duty
    for (int EndStepDuty::*field : {&EndStepDuty::condition, &EndStepDuty::conditionSourcePlayerId,
                                    &EndStepDuty::conditionSourceCardId, &EndStepDuty::conditionSourceZoneChanges}) {
        const auto setField = [&](int value) {
            EndStepDuty changed = game->getEndStepDuties().first();
            changed.*field = value;
            game->removeEndStepDuty(0, land->getId());
            game->reinstateEndStepDuty(changed);
        };
        GameStateDelta &delta = roundTrip([&] { setField(7); }, "end-step duty condition");
        ASSERT_TRUE(delta.rules && delta.rules->effects);
        ASSERT_EQ(game->getEndStepDuties().size(), 1);
        EXPECT_EQ(game->getEndStepDuties().first().*field, base.*field); // the round trip ends at its "before"
    }
}

TEST_F(GameStateSnapshotTest, TriggerEventChangeOutsideItsIdentifyingFieldsIsSeenAndRestored)
{
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::RolledDie;
    event.name = "Die";
    event.rollSides = 6;
    game->setTriggerEvents({event});
    // rollSides, providerId and counterType are not what names an event, but a restore has to put them back
    roundTrip(
        [&] {
            TriggerEvent changed = event;
            changed.rollSides = 20;
            changed.providerId = "other";
            changed.counterType = "+1/+1";
            game->setTriggerEvents({changed});
        },
        "trigger event field");
    ASSERT_EQ(game->takeTriggerEvents().size(), 1);
}

TEST_F(GameStateSnapshotTest, LandDropCountRoundTrip)
{
    GameStateDelta &delta = roundTrip([&] { EXPECT_EQ(game->noteLandPlayed(0), 1); }, "land drop");
    ASSERT_TRUE(delta.rules && delta.rules->history);
    roundTrip(
        [&] {
            game->noteLandPlayed(0);
            EXPECT_EQ(game->noteLandPlayed(0), 2);
        },
        "second land drop");
    game->noteLandPlayed(0);
    roundTrip([&] { game->forgetLandPlayed(0); }, "land drop taken back");
}

TEST_F(GameStateSnapshotTest, TokenDestroyedAfterSnapshotComesBackAndIsParkedNotDeleted)
{
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    moveTo(players[0], token, ZoneNames::GRAVE);
    EXPECT_TRUE(game->snapshotRegistry().isParked(token));
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    GameStateDelta delta = GameStateDelta::diff(before, after);
    EXPECT_TRUE(delta.cards.contains(token));
    ASSERT_TRUE(delta.apply(game));
    EXPECT_EQ(token->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_FALSE(game->snapshotRegistry().isParked(token));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

#define WITH_APP                                                                                                       \
    int argc = 1;                                                                                                      \
    char name[] = "game_state_snapshot_test";                                                                          \
    char *argv[] = {name, nullptr};                                                                                    \
    QCoreApplication app(argc, argv) // deleteLater is only carried out while there is one

// Restoring past a token that stashes a captured card retires the token, and must not free the card with it.
TEST_F(GameStateSnapshotTest, RestorePastATokenThatStashesACapturedCardKeepsTheCard)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    QPointer<Server_Card> token = transformInto(players[0], land);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(land->getZone(), nullptr);

    ASSERT_TRUE(before.restore(game));
    flushDeletes();
    EXPECT_TRUE(token.isNull()) << "the token is not in the snapshot, so it is deleted";
    ASSERT_FALSE(land.isNull()) << "the land is back in play and must outlive the token";
    EXPECT_EQ(land->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
    game->snapshotRegistry().release(&before);
    flushDeletes();
    EXPECT_FALSE(land.isNull());
}

// The game destroying a token parks the held card stashed behind it rather than freeing it with the token.
TEST_F(GameStateSnapshotTest, DestroyingATokenParksTheHeldCardStashedBehindIt)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    QPointer<Server_Card> token = transformInto(players[0], land);
    ASSERT_NE(token, nullptr);

    destroyKeepingStash(token);
    flushDeletes();
    EXPECT_TRUE(token.isNull()) << "nothing holds the token";
    ASSERT_FALSE(land.isNull()) << "the held land is parked, not freed with the token";
    EXPECT_TRUE(game->snapshotRegistry().isParked(land));

    ASSERT_TRUE(before.restore(game));
    EXPECT_FALSE(game->snapshotRegistry().isParked(land));
    EXPECT_EQ(land->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

// Transforming into a token retires it through the snapshot registry: a held snapshot keeps it alive, and
// restoring that snapshot brings it back instead of writing to a freed object.
TEST_F(GameStateSnapshotTest, TransformingIntoAHeldTokenParksItAndRestoreBringsItBack)
{
    WITH_APP;
    QPointer<Server_Card> token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    ASSERT_TRUE(before.referencedCards().contains(token.data()));

    QPointer<Server_Card> shapeshifter = transformInto(players[0], token);
    ASSERT_NE(shapeshifter, nullptr);
    flushDeletes();
    ASSERT_FALSE(token.isNull()) << "the held snapshot names the token, so it is parked, not freed";
    EXPECT_TRUE(game->snapshotRegistry().isParked(token));

    ASSERT_TRUE(before.restore(game));
    EXPECT_EQ(token->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_FALSE(game->snapshotRegistry().isParked(token));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
    flushDeletes();
    EXPECT_TRUE(shapeshifter.isNull()) << "the transform token is not in the snapshot, so it is deleted";
    game->snapshotRegistry().release(&before);
    flushDeletes();
}

// release() deletes a parked token; the card once stashed behind it is back in play and must survive.
TEST_F(GameStateSnapshotTest, ReleasingAParkedTokenKeepsTheCardOnceStashedBehindIt)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    GameStateSnapshot first = GameStateSnapshot::capture(game);
    hold(first);
    QPointer<Server_Card> token = transformInto(players[0], land);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot second = GameStateSnapshot::capture(game);
    hold(second);
    ASSERT_TRUE(second.cards.contains(token));

    destroyKeepingStash(token);
    EXPECT_TRUE(game->snapshotRegistry().isParked(token));
    EXPECT_TRUE(game->snapshotRegistry().isParked(land));

    ASSERT_TRUE(first.restore(game));
    EXPECT_EQ(land->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    game->snapshotRegistry().release(&second);
    flushDeletes();
    EXPECT_TRUE(token.isNull()) << "only the released snapshot named the token";
    ASSERT_FALSE(land.isNull()) << "the land is in play and must outlive the token";
    EXPECT_EQ(land->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_TRUE(first.sameAs(GameStateSnapshot::capture(game)));
}

// A parked token comes back with its stash: restoring the snapshot that names both puts the pointer back.
TEST_F(GameStateSnapshotTest, RestoringADestroyedTokenPutsItsStashBack)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    QPointer<Server_Card> token = transformInto(players[0], land);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);

    destroyKeepingStash(token);
    flushDeletes();
    ASSERT_FALSE(token.isNull());
    ASSERT_FALSE(land.isNull());
    ASSERT_TRUE(before.restore(game));
    EXPECT_EQ(token->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(gamestate::Access::stashOf(token), land.data());
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

// A delta that names a card but not its unchanged stash still keeps the stash alive, since apply() points
// the card back at it.
TEST_F(GameStateSnapshotTest, ADeltaHoldsTheUnchangedStashOfACardItNames)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    QPointer<Server_Card> token = transformInto(players[0], land);
    ASSERT_NE(token, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    tap(players[0], token);
    GameStateDelta delta = GameStateDelta::diff(before, GameStateSnapshot::capture(game));
    ASSERT_TRUE(delta.cards.contains(token));
    ASSERT_FALSE(delta.cards.contains(land)) << "the stash did not change";
    EXPECT_TRUE(delta.referencedCards().contains(land));

    game->snapshotRegistry().hold(&delta, delta.referencedCards());
    destroyKeepingStash(token);
    flushDeletes();
    ASSERT_FALSE(land.isNull()) << "the delta needs the stash";
    EXPECT_TRUE(game->snapshotRegistry().isParked(land));
    undoentries::clearKeyframes(game); // the undo history's own keyframe names the land too, so let it go
    game->snapshotRegistry().release(&delta);
    flushDeletes();
    EXPECT_TRUE(token.isNull());
    EXPECT_TRUE(land.isNull());
}

// Transforming a token gives it up rather than stashing it; a held snapshot that names it parks it, so a
// restore brings it back instead of writing to a freed card.
TEST_F(GameStateSnapshotTest, TransformingAHeldTokenParksItAndRestoreBringsItBack)
{
    WITH_APP;
    QPointer<Server_Card> soldier = makeToken(players[0]);
    ASSERT_NE(soldier, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);

    QPointer<Server_Card> shifter = transformInto(players[0], soldier);
    ASSERT_NE(shifter, nullptr);
    flushDeletes();
    ASSERT_FALSE(soldier.isNull()) << "the held token is parked, not freed";
    EXPECT_TRUE(game->snapshotRegistry().isParked(soldier));
    EXPECT_EQ(gamestate::Access::stashOf(shifter), nullptr) << "a token is never stashed";

    ASSERT_TRUE(before.restore(game));
    flushDeletes();
    EXPECT_TRUE(shifter.isNull()) << "the snapshot does not name the new token";
    ASSERT_FALSE(soldier.isNull());
    EXPECT_FALSE(game->snapshotRegistry().isParked(soldier));
    EXPECT_EQ(soldier->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

// With no snapshot holding it, a transformed token is still deleted.
TEST_F(GameStateSnapshotTest, TransformingAnUnheldTokenDeletesIt)
{
    WITH_APP;
    QPointer<Server_Card> soldier = makeToken(players[0]);
    ASSERT_NE(soldier, nullptr);
    QPointer<Server_Card> shifter = transformInto(players[0], soldier);
    ASSERT_NE(shifter, nullptr);
    flushDeletes();
    EXPECT_TRUE(soldier.isNull());
}

// Transforming a token that stashes a card moves the stash to the new token and gives up the old token; a
// held snapshot naming the old token keeps it, and a restore puts the old token back with its stash.
TEST_F(GameStateSnapshotTest, TransformingAHeldTokenThatStashesACardKeepsBoth)
{
    WITH_APP;
    QPointer<Server_Card> land = put(players[0], ZoneNames::TABLE);
    QPointer<Server_Card> first = transformInto(players[0], land);
    ASSERT_NE(first, nullptr);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);

    // transformInto finds the new token: the first one leaves the table when it is transformed.
    QPointer<Server_Card> second = transformInto(players[0], first);
    ASSERT_NE(second, nullptr);
    flushDeletes();
    ASSERT_FALSE(first.isNull()) << "the held token is parked, not freed";
    EXPECT_TRUE(game->snapshotRegistry().isParked(first));
    EXPECT_EQ(gamestate::Access::stashOf(second), land.data()) << "the land moves to the new token";
    EXPECT_EQ(gamestate::Access::stashOf(first), nullptr);

    ASSERT_TRUE(before.restore(game));
    flushDeletes();
    EXPECT_TRUE(second.isNull());
    ASSERT_FALSE(first.isNull());
    ASSERT_FALSE(land.isNull());
    EXPECT_EQ(first->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(gamestate::Access::stashOf(first), land.data());
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

TEST_F(GameStateSnapshotTest, RestoreKeepsTheCounterTypeWhenAnIdIsReused)
{
    // newCounterId is max+1, so after a delete the next counter gets the same id with another type.
    const int id = addCounter(players[0], QStringLiteral("poison"), 1);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);

    deleteCounter(players[0], id);
    ASSERT_EQ(addCounter(players[0], QStringLiteral("Tax: X"), 4), id);

    ASSERT_TRUE(before.restore(game));
    const Server_Counter *counter = players[0]->getCounters().value(id, nullptr);
    ASSERT_NE(counter, nullptr);
    EXPECT_EQ(counter->getName(), QStringLiteral("poison"));
    EXPECT_EQ(counter->getCount(), 1);
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

TEST_F(GameStateSnapshotTest, ApplyDiffKeepsTheCounterTypeWhenAnIdIsReused)
{
    const int id = addCounter(players[0], QStringLiteral("poison"), 1);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);

    deleteCounter(players[0], id);
    ASSERT_EQ(addCounter(players[0], QStringLiteral("Tax: X"), 4), id);
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    hold(after);

    GameStateDelta delta = GameStateDelta::diff(before, after);
    game->snapshotRegistry().hold(&delta, delta.referencedCards());
    ASSERT_TRUE(delta.apply(game));
    const Server_Counter *counter = players[0]->getCounters().value(id, nullptr);
    ASSERT_NE(counter, nullptr);
    EXPECT_EQ(counter->getName(), QStringLiteral("poison"));
    EXPECT_EQ(counter->getCount(), 1);
    EXPECT_TRUE(before.sameAs(GameStateSnapshot::capture(game)));
}

TEST_F(GameStateSnapshotTest, RestoreAllPutsBackEveryCardField)
{
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    const Server_CardState saved = land->captureAll();
    tap(players[0], land);
    land->setCounter(0, 5);
    Server_CardState changed = land->captureAll();
    changed.rules.summoningSick = !saved.rules.summoningSick;
    changed.rules.damage = saved.rules.damage + 4;
    changed.rules.activeFace = saved.rules.activeFace + QStringLiteral("x");
    land->restoreAll(changed);
    EXPECT_EQ(land->captureAll().rules.damage, saved.rules.damage + 4);
    land->restoreAll(saved);
    EXPECT_TRUE(gamestate::sameCard(land->captureAll(), saved));
}

TEST_F(GameStateSnapshotTest, MeasuresSizes)
{
    Server_Card *token = nullptr;
    mutate(token);
    constexpr int kCopies = 200;
    std::vector<std::unique_ptr<GameStateSnapshot>> copies;
    copies.reserve(kCopies);
    const size_t before = heapBytes();
    for (int i = 0; i < kCopies; ++i) {
        copies.push_back(std::make_unique<GameStateSnapshot>(GameStateSnapshot::capture(game)));
    }
    const size_t perSnapshot = (heapBytes() - before) / kCopies;

    GameStateSnapshot a = GameStateSnapshot::capture(game);
    tap(players[0], players[0]->getZones().value(ZoneNames::TABLE)->getCards().first());
    counter(players[0], players[0]->getZones().value(ZoneNames::TABLE)->getCards().first(), 4);
    GameStateSnapshot b = GameStateSnapshot::capture(game);
    std::vector<std::unique_ptr<GameStateDelta>> deltas;
    const size_t beforeDeltas = heapBytes();
    for (int i = 0; i < kCopies; ++i) {
        deltas.push_back(std::make_unique<GameStateDelta>(GameStateDelta::diff(a, b)));
    }
    const size_t perDelta = (heapBytes() - beforeDeltas) / kCopies;
    int cardCount = 0;
    for (const auto &z : a.zones) {
        cardCount += z.cards.size();
    }
    std::cout << "[sizes] sizeof(Server_Card)=" << sizeof(Server_Card)
              << " sizeof(Server_CardState)=" << sizeof(Server_CardState) << " cards_in_game=" << cardCount
              << " bytes_per_snapshot=" << perSnapshot
              << " delta_est_bytes(tap+counter)=" << deltas[0]->cards.size() * sizeof(Server_CardState)
              << " delta_heap_measured(noisy)=" << perDelta << " delta_cards=" << deltas[0]->cards.size() << std::endl;
    std::cout << "[delta] zones=" << deltas[0]->zones.size() << " added=" << deltas[0]->added.size();
    for (auto it = deltas[0]->players.constBegin(); it != deltas[0]->players.constEnd(); ++it) {
        std::cout << " p" << it.key() << "{ap=" << bool(it.value().ap) << " arrows=" << bool(it.value().arrows)
                  << " ps=" << bool(it.value().ps) << " counters=" << bool(it.value().counters)
                  << " mana=" << bool(it.value().mana) << "}";
    }
    std::cout << std::endl;
    EXPECT_EQ(deltas[0]->cards.size(), 1);
    if (kTimeAndSizeHold) {
        EXPECT_GT(perSnapshot, 0u);
    }
}

TEST_F(GameStateSnapshotTest, PerItemRestoreKeepsNewerStackAndZoneItemsAfterEarlierRemoval)
{
    // Stack: before = [s0, s1], entry removes s0 -> after = [s1], newer s2 arrives -> current = [s1, s2].
    // Restoring must yield [s0, s1, s2], not [s0, s2, s1].
    const auto putAtEnd = [&](Server_Player *player, const char *to) -> Server_Card * {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *zone = player->getZones().value(to);
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, -1, 0), Response::RespOk);
        return zone->getCards().last();
    };
    Server_Card *s0 = putAtEnd(players[0], ZoneNames::STACK);
    Server_Card *s1 = putAtEnd(players[0], ZoneNames::STACK);
    ASSERT_EQ(game->stack().getStackOrder().size(), 2);
    ASSERT_EQ(game->stack().getStackOrder().at(0).cardId, s0->getId());
    ASSERT_EQ(game->stack().getStackOrder().at(1).cardId, s1->getId());

    GameStateSnapshot beforeStack = GameStateSnapshot::capture(game);
    hold(beforeStack);
    moveTo(players[0], s0, ZoneNames::GRAVE);
    GameStateSnapshot afterStack = GameStateSnapshot::capture(game);
    GameStateDelta stackDelta = GameStateDelta::diff(beforeStack, afterStack);
    game->snapshotRegistry().hold(&stackDelta, stackDelta.referencedCards());

    Server_Card *s2 = putAtEnd(players[0], ZoneNames::STACK);
    ASSERT_EQ(game->stack().getStackOrder().size(), 2);
    ASSERT_EQ(game->stack().getStackOrder().at(0).cardId, s1->getId());
    ASSERT_EQ(game->stack().getStackOrder().at(1).cardId, s2->getId());

    QString why;
    ASSERT_TRUE(stackDelta.apply(game, &why)) << why.toStdString();
    const QList<StackRef> order = game->stack().getStackOrder();
    ASSERT_EQ(order.size(), 3);
    EXPECT_EQ(order.at(0).cardId, s0->getId());
    EXPECT_EQ(order.at(1).cardId, s1->getId());
    EXPECT_EQ(order.at(2).cardId, s2->getId());
    game->snapshotRegistry().release(&stackDelta);

    // Non-stack zone: before = [a, b, c], entry removes a -> after = [b, c], newer n arrives -> current = [b, c, n].
    // Restoring must yield [a, b, c, n], not [a, b, n, c].
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    // s0 was put back on stack by stackDelta.apply, so grave is empty again.
    ASSERT_EQ(grave->getCards().size(), 0);
    Server_Card *a = putAtEnd(players[0], ZoneNames::GRAVE);
    Server_Card *b = putAtEnd(players[0], ZoneNames::GRAVE);
    Server_Card *c = putAtEnd(players[0], ZoneNames::GRAVE);
    ASSERT_EQ(grave->getCards(), (QList<Server_Card *>{a, b, c}));

    GameStateSnapshot beforeGrave = GameStateSnapshot::capture(game);
    hold(beforeGrave);
    moveTo(players[0], a, ZoneNames::HAND);
    GameStateSnapshot afterGrave = GameStateSnapshot::capture(game);
    GameStateDelta graveDelta = GameStateDelta::diff(beforeGrave, afterGrave);
    game->snapshotRegistry().hold(&graveDelta, graveDelta.referencedCards());

    Server_Card *n = putAtEnd(players[0], ZoneNames::GRAVE);
    ASSERT_EQ(grave->getCards(), (QList<Server_Card *>{b, c, n}));

    why.clear();
    ASSERT_TRUE(graveDelta.apply(game, &why)) << why.toStdString();
    EXPECT_EQ(grave->getCards(), (QList<Server_Card *>{a, b, c, n}));
    game->snapshotRegistry().release(&graveDelta);
}

TEST_F(GameStateSnapshotTest, AccessRestoreManaPreservesNewerRestrictedPersistentCombatAndCompanionState)
{
    Server_Player *p = players[0];
    const int p0 = p->getPlayerId();
    const int g = rules::ManaPool::indexOf(QLatin1Char('G'));
    const int r = rules::ManaPool::indexOf(QLatin1Char('R'));

    rules::ManaLot lotA;
    lotA.type = g;
    lotA.count = 1;
    p->restrictedMana().add(lotA);
    p->addPersistentMana(g, 1);
    p->addCombatMana(g, 1);
    p->setCompanionActionUsed(false);
    const GameStateSnapshot before = GameStateSnapshot::capture(game);

    // Simulate a step/phase emptying the pool.
    ManaState afterMana = before.players.value(p0).mana;
    ASSERT_TRUE(afterMana.restricted.remove({lotA}));
    afterMana.persistent.at(g) = 0;
    afterMana.combat.at(g) = 0;
    ManaRecord emptied;
    emptied.kind = ManaRecord::PoolEmptied;
    emptied.serial = ++afterMana.actionsRecorded;
    afterMana.history.append(emptied);
    gamestate::Access::restoreMana(*p, afterMana, nullptr);
    const GameStateSnapshot after = GameStateSnapshot::capture(game);

    // Newer mana action after the phase change: adds restricted/persistent/combat mana and uses companion action.
    rules::ManaLot lotB;
    lotB.type = r;
    lotB.count = 1;
    ManaState liveMana = afterMana;
    liveMana.restricted.add(lotB);
    liveMana.persistent.at(r) = 1;
    liveMana.combat.at(r) = 1;
    liveMana.companionActionUsed = true;
    ManaRecord newer;
    newer.kind = ManaRecord::TapForMana;
    newer.lotsAdded.append(lotB);
    newer.serial = ++liveMana.actionsRecorded;
    liveMana.history.append(newer);
    gamestate::Access::restoreMana(*p, liveMana, nullptr);

    const ManaState beforeMana = before.players.value(p0).mana;
    gamestate::Access::restoreMana(*p, beforeMana, &afterMana);
    const GameStateSnapshot restored = GameStateSnapshot::capture(game);
    const ManaState &mana = restored.players.value(p0).mana;

    EXPECT_EQ(p->restrictedMana().total(g), 1);
    EXPECT_EQ(p->restrictedMana().total(r), 1);
    EXPECT_EQ(p->getPersistentMana().at(g), 1);
    EXPECT_EQ(p->getPersistentMana().at(r), 1);
    EXPECT_EQ(p->getCombatMana().at(g), 1);
    EXPECT_EQ(p->getCombatMana().at(r), 1);
    EXPECT_TRUE(p->isCompanionActionUsed());
    ASSERT_EQ(mana.history.size(), 1);
    EXPECT_EQ(mana.history.first().kind, ManaRecord::TapForMana);
    EXPECT_GE(mana.actionsRecorded, mana.history.first().serial);
    EXPECT_TRUE(p->restrictedMana().remove({lotB}));
}

TEST_F(GameStateSnapshotTest, ApplyRefusesWhenNewerManaActionNamesAMovedCardInNonPrimaryFields)
{
    Server_Player *p = players[0];
    const int p0 = p->getPlayerId();
    Server_Card *card = put(p, ZoneNames::TABLE);
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    moveTo(p, card, ZoneNames::GRAVE);
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    GameStateDelta delta = GameStateDelta::diff(before, after);
    game->snapshotRegistry().hold(&delta, delta.referencedCards());
    const int movedId = card->getId();

    const ManaState baseMana = after.players.value(p0).mana;
    const auto makeCase = [&](const char *label, const std::function<void(ManaRecord &)> &fill) {
        ManaState withRecord = baseMana;
        ManaRecord rec;
        rec.kind = ManaRecord::PayCost;
        rec.cardId = 9999; // unrelated primary cardId
        rec.cardName = QStringLiteral("Unrelated");
        fill(rec);
        rec.serial = ++withRecord.actionsRecorded;
        withRecord.history.append(rec);
        gamestate::Access::restoreMana(*p, withRecord, nullptr);
        QString why;
        EXPECT_FALSE(delta.apply(game, &why)) << label;
        EXPECT_FALSE(why.isEmpty()) << label;
    };

    makeCase("tappedIds", [&](ManaRecord &rec) {
        rec.tappedIds.append(movedId);
        rec.tappedNames.append(QStringLiteral("Forest"));
    });
    makeCase("untappedPicks",
             [&](ManaRecord &rec) { rec.untappedPicks.append({p0, movedId, QStringLiteral("Forest")}); });
    makeCase("sacrificedCardIds", [&](ManaRecord &rec) { rec.sacrificedCardIds.append(movedId); });
    makeCase("altExiled", [&](ManaRecord &rec) {
        ManaRecord::AltExiled ex;
        ex.cardId = movedId;
        ex.name = QStringLiteral("Forest");
        rec.altExiled.append(ex);
    });
    makeCase("altLeft", [&](ManaRecord &rec) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::LeaveBattlefield;
        ResolveSnapshotCard left;
        left.ownerId = p0;
        left.movedCardId = movedId;
        left.name = QStringLiteral("Forest");
        step.leftBattlefield.append(left);
        rec.altLeft.append(step);
    });
    makeCase("unattachedForCost", [&](ManaRecord &rec) { rec.unattachedForCost.append({p0, movedId, p0, 9998, 0}); });
    makeCase("loyaltySourceId", [&](ManaRecord &rec) {
        rec.loyaltyRecorded = true;
        rec.loyaltySourceId = movedId;
        rec.loyaltySourceName = QStringLiteral("Forest");
    });
    makeCase("counterAllSourceId", [&](ManaRecord &rec) {
        rec.counterAllRecorded = true;
        rec.counterAllSourceId = movedId;
    });

    gamestate::Access::restoreMana(*p, baseMana, nullptr);
    game->snapshotRegistry().release(&delta);
}

TEST_F(GameStateSnapshotTest, PlaceKeptGridCardSkipsAttachedCards)
{
    Server_Player *p = players[0];
    Server_Card *host = put(p, ZoneNames::TABLE);
    Server_Card *aura = put(p, ZoneNames::TABLE);
    attach(p, aura, host);
    ASSERT_EQ(aura->getParentCard(), host);
    ASSERT_EQ(aura->getX(), -1);

    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    gamestate::Access::placeKeptGridCard(*table, aura);

    EXPECT_EQ(aura->getX(), -1);
    const GameStateSnapshot now = GameStateSnapshot::capture(game);
    const CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    for (const auto &row : tableState.coordinateMap) {
        for (const Server_Card *placed : row) {
            EXPECT_NE(placed, aura);
        }
    }
}

TEST_F(GameStateSnapshotTest, MergedDeltaPreservesStackOrderAfter)
{
    for (int i = 0; i < 3; ++i) {
        put(players[0], ZoneNames::HAND);
    }
    put(players[1], ZoneNames::HAND);
    const auto putOnStack = [&](Server_Player *player) -> Server_Card * {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        Server_Card *card = hand->getCards().first();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&move}, stack, -1, 0), Response::RespOk);
        return stack->getCards().last();
    };
    Server_Card *s0 = putOnStack(players[0]);

    GameStateSnapshot snap0 = GameStateSnapshot::capture(game);
    hold(snap0);
    Server_Card *s1 = putOnStack(players[0]);
    GameStateSnapshot snap1 = GameStateSnapshot::capture(game);
    hold(snap1);
    Server_Card *s2 = putOnStack(players[0]);
    GameStateSnapshot snap2 = GameStateSnapshot::capture(game);

    const GameStateDelta d1 = GameStateDelta::diff(snap0, snap1);
    const GameStateDelta d2 = GameStateDelta::diff(snap1, snap2);
    GameStateDelta merged = d1.mergedWith(d2);
    ASSERT_TRUE(merged.rules && merged.rules->stackOrderAfter);
    EXPECT_EQ(merged.rules->stackOrderAfter->size(), 3);
    game->snapshotRegistry().hold(&merged, merged.referencedCards());

    Server_Card *s3 = putOnStack(players[1]);
    ASSERT_EQ(game->stack().getStackOrder().size(), 4);

    QString why;
    ASSERT_TRUE(merged.apply(game, &why)) << why.toStdString();
    const QList<StackRef> order = game->stack().getStackOrder();
    ASSERT_EQ(order.size(), 2);
    EXPECT_EQ(order.at(0).cardId, s0->getId());
    EXPECT_EQ(order.at(1).cardId, s3->getId());
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards(), (QList<Server_Card *>{s0}));
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::STACK)->getCards(), (QList<Server_Card *>{s3}));
    EXPECT_FALSE(players[0]->getZones().value(ZoneNames::STACK)->getCards().contains(s1));
    EXPECT_FALSE(players[0]->getZones().value(ZoneNames::STACK)->getCards().contains(s2));
    game->snapshotRegistry().release(&merged);
}

TEST_F(GameStateSnapshotTest, MergedDeltaUpdatesCountersAfterToFinalCount)
{
    Server_Player *p = players[0];
    setLife(p, 20);
    GameStateSnapshot snap0 = GameStateSnapshot::capture(game);
    hold(snap0);
    setLife(p, 18);
    GameStateSnapshot snap1 = GameStateSnapshot::capture(game);
    hold(snap1);
    setLife(p, 15);
    GameStateSnapshot snap2 = GameStateSnapshot::capture(game);

    const GameStateDelta d1 = GameStateDelta::diff(snap0, snap1);
    const GameStateDelta d2 = GameStateDelta::diff(snap1, snap2);
    GameStateDelta merged = d1.mergedWith(d2);
    game->snapshotRegistry().hold(&merged, merged.referencedCards());

    // Later independent life change: 15 -> 12 (-3). Undoing merged (20 -> 15, i.e. -5) must yield 12 + 20 - 15 = 17.
    setLife(p, 12);
    QString why;
    ASSERT_TRUE(merged.apply(game, &why)) << why.toStdString();
    EXPECT_EQ(p->getCounters().value(0)->getCount(), 17);
    game->snapshotRegistry().release(&merged);
}

TEST_F(GameStateSnapshotTest, WriteBackDoesNotRePlaceCardAttachedByLaterEntry)
{
    Server_Player *p = players[0];
    Server_Card *host = put(p, ZoneNames::TABLE);
    Server_Card *aura = put(p, ZoneNames::TABLE);
    Server_Card *other = put(p, ZoneNames::TABLE);
    ASSERT_GE(aura->getX(), 0);

    // Entry moves `other` off TABLE so TABLE's zone snapshot is recorded; `aura` stays unattached on TABLE and
    // untouched.
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    moveTo(p, other, ZoneNames::GRAVE);
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    GameStateDelta delta = GameStateDelta::diff(before, after);
    ASSERT_TRUE(delta.zones.contains({p->getPlayerId(), QString(ZoneNames::TABLE)}));
    ASSERT_FALSE(delta.cards.contains(aura));
    game->snapshotRegistry().hold(&delta, delta.referencedCards());

    // Later entry attaches `aura` to `host`.
    attach(p, aura, host);
    ASSERT_EQ(aura->getParentCard(), host);
    ASSERT_EQ(aura->getX(), -1);
    const int attachedY = aura->getY();

    QString why;
    ASSERT_TRUE(delta.apply(game, &why)) << why.toStdString();
    EXPECT_EQ(aura->getParentCard(), host);
    EXPECT_EQ(aura->getX(), -1);
    EXPECT_EQ(aura->getY(), attachedY);
    const GameStateSnapshot now = GameStateSnapshot::capture(game);
    const CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    for (const auto &row : tableState.coordinateMap) {
        for (const Server_Card *placed : row) {
            EXPECT_NE(placed, aura);
        }
    }
    game->snapshotRegistry().release(&delta);
}

TEST_F(GameStateSnapshotTest, WriteBackPlacesCardDetachedByLaterEntry)
{
    Server_Player *p = players[0];
    Server_Card *host = put(p, ZoneNames::TABLE);
    Server_Card *equip = put(p, ZoneNames::TABLE);
    Server_Card *other = put(p, ZoneNames::TABLE);
    attach(p, equip, host);
    ASSERT_EQ(equip->getParentCard(), host);
    ASSERT_EQ(equip->getX(), -1);

    // Entry moves `other` off TABLE so TABLE's zone snapshot is recorded; `equip` stays attached in `before`.
    GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(before);
    moveTo(p, other, ZoneNames::GRAVE);
    GameStateSnapshot after = GameStateSnapshot::capture(game);
    GameStateDelta delta = GameStateDelta::diff(before, after);
    ASSERT_TRUE(delta.zones.contains({p->getPlayerId(), QString(ZoneNames::TABLE)}));
    ASSERT_FALSE(delta.cards.contains(equip));
    game->snapshotRegistry().hold(&delta, delta.referencedCards());

    // Later entry unattaches `equip`, placing it on the grid with non-negative coordinates.
    {
        GameEventStorage ges;
        p->unattachCard(ges, equip);
    }
    ASSERT_EQ(equip->getParentCard(), nullptr);
    ASSERT_GE(equip->getX(), 0);
    ASSERT_GE(equip->getY(), 0);

    QString why;
    ASSERT_TRUE(delta.apply(game, &why)) << why.toStdString();
    EXPECT_EQ(equip->getParentCard(), nullptr);
    EXPECT_GE(equip->getX(), 0);
    EXPECT_GE(equip->getY(), 0);
    const GameStateSnapshot now = GameStateSnapshot::capture(game);
    const CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    EXPECT_EQ(tableState.coordinateMap.value(equip->getY()).value(equip->getX()), equip);
    game->snapshotRegistry().release(&delta);
}

TEST_F(GameStateSnapshotTest, PlaceKeptGridCardDoesNotStackOnCollision)
{
    Server_Player *p = players[0];
    Server_Card *first = put(p, ZoneNames::TABLE);
    Server_Card *second = put(p, ZoneNames::TABLE);
    ASSERT_GE(first->getX(), 0);

    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const int occupiedX = first->getX();
    const int occupiedY = first->getY();
    gamestate::Access::removeFromCoordMap(*table, second, second->getX(), second->getY());
    second->setCoords(occupiedX, occupiedY);

    gamestate::Access::placeKeptGridCard(*table, second);

    EXPECT_EQ(second->getY(), occupiedY);
    EXPECT_EQ(second->getX() % 3, 0);
    EXPECT_NE(second->getX(), occupiedX);
    const GameStateSnapshot now = GameStateSnapshot::capture(game);
    const CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    EXPECT_EQ(tableState.coordinateMap.value(occupiedY).value(occupiedX), first);
    EXPECT_EQ(tableState.coordinateMap.value(second->getY()).value(second->getX()), second);
}

// A field the snapshot comparison left out made a change to it look like no change, so undo kept it.

TEST_F(GameStateSnapshotTest, EveryEndOfTurnBuffFieldIsSeenAndRestored)
{
    Server_Card *land = put(players[0], ZoneNames::TABLE);
    EndOfTurnBuff base;
    base.targetPlayerId = 0;
    base.targetCardId = land->getId();
    base.addPower = 1;
    effecthandlers::addBuffsRecordedByCaller(game, {base});
    const std::vector<std::pair<const char *, std::function<void(EndOfTurnBuff &)>>> changes = {
        {"whileFaceDown", [](EndOfTurnBuff &b) { b.whileFaceDown = true; }},
        {"cantHaveKeywords", [](EndOfTurnBuff &b) { b.cantHaveKeywords << "Flying"; }},
        {"mustAttackPlayerId", [](EndOfTurnBuff &b) { b.mustAttackPlayerId = 1; }},
        {"preventAnyVictim", [](EndOfTurnBuff &b) { b.preventAnyVictim = true; }},
    };
    for (const auto &[what, change] : changes) {
        const EndOfTurnBuff before = game->buffs().getEotBuffs().first();
        GameStateDelta &delta = roundTrip(
            [&] {
                EndOfTurnBuff changed = game->buffs().getEotBuffs().first();
                change(changed);
                game->buffs().removeEotBuffs({game->buffs().getEotBuffs().first()});
                game->putEotBuffBack(changed);
            },
            what);
        ASSERT_TRUE(delta.rules && delta.rules->effects) << what;
        ASSERT_EQ(game->buffs().getEotBuffs().size(), 1) << what;
        EXPECT_TRUE(gamestate::rsame(game->buffs().getEotBuffs().first(), before)) << what;
    }
}

TEST_F(GameStateSnapshotTest, EveryPlayPermissionFieldIsSeenAndRestored)
{
    Server_Card *card = put(players[0], ZoneNames::TABLE);
    Server_Card *host = put(players[0], ZoneNames::TABLE);
    serverrules::PlayPermission grant;
    grant.playerId = 0;
    grant.cardPlayerId = 0;
    grant.zone = ZoneNames::TABLE;
    grant.cardId = card->getId();
    grant.card = card;
    game->getPlayBook().restore({grant});
    const std::vector<std::pair<const char *, std::function<void(serverrules::PlayPermission &)>>> changes = {
        {"reason", [](serverrules::PlayPermission &g) { g.reason = serverrules::PlayReason::Impulse; }},
        {"effectHost", [&](serverrules::PlayPermission &g) { g.effectHost = host; }},
        {"faceDownCard", [](serverrules::PlayPermission &g) { g.faceDownCard = true; }},
        {"imprintHost", [&](serverrules::PlayPermission &g) { g.imprintHost = host; }},
        {"imprintHostChanges", [](serverrules::PlayPermission &g) { g.imprintHostChanges = 3; }},
    };
    for (const auto &[what, change] : changes) {
        const QList<serverrules::PlayPermission> before = game->getPlayBook().snapshot();
        roundTrip(
            [&] {
                QList<serverrules::PlayPermission> changed = game->getPlayBook().snapshot();
                change(changed.first());
                game->getPlayBook().restore(changed);
            },
            what);
        EXPECT_TRUE(gamestate::rsame(game->getPlayBook().snapshot(), before)) << what;
    }
}

TEST_F(GameStateSnapshotTest, CastSourcesEffectHostsAreSeenAndRestored)
{
    Server_Card *spell = put(players[0], ZoneNames::TABLE);
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    game->getPlayBook().noteCastSources(spell, {QPointer<QObject>(source)});
    roundTrip(
        [&] { game->getPlayBook().noteCastSources(spell, {QPointer<QObject>(source)}, {QPointer<QObject>(source)}); },
        "cast sources effect hosts");
}

TEST_F(GameStateSnapshotTest, EveryTriggerEventFieldIsSeenAndRestored)
{
    TriggerEvent base;
    base.kind = rules::TriggerSpec::Event::RolledDie;
    base.name = "Die";
    base.batch << ZoneBatchCard{};
    game->setTriggerEvents({base});
    const std::vector<std::pair<const char *, std::function<void(TriggerEvent &)>>> changes = {
        {"destroyed", [](TriggerEvent &e) { e.destroyed = true; }},
        {"causerId", [](TriggerEvent &e) { e.causerId = 1; }},
        {"voteVoters", [](TriggerEvent &e) { e.voteVoters << 1; }},
        {"voteChoices", [](TriggerEvent &e) { e.voteChoices << "grace"; }},
        {"rollNumber", [](TriggerEvent &e) { e.rollNumber = 2; }},
        {"tappedCostPaid", [](TriggerEvent &e) { e.tappedCostPaid = true; }},
        {"damagedMarkedAtEvent", [](TriggerEvent &e) { e.damagedMarkedAtEvent = 2; }},
        {"upkeepPaid", [](TriggerEvent &e) { e.upkeepPaid = true; }},
        {"batch zoneChanges", [](TriggerEvent &e) { e.batch.first().zoneChanges = 4; }},
    };
    for (const auto &[what, change] : changes) {
        roundTrip(
            [&] {
                TriggerEvent changed = base;
                change(changed);
                game->setTriggerEvents({changed});
            },
            what);
        const QList<TriggerEvent> now = game->takeTriggerEvents();
        ASSERT_EQ(now.size(), 1) << what;
        EXPECT_TRUE(gamestate::rsame(now.first(), base)) << what;
        game->setTriggerEvents({base});
    }
}

TEST_F(GameStateSnapshotTest, EveryPendingResolveFieldIsCompared)
{
    PendingResolve base;
    base.spec.options << PromptOption{};
    const std::vector<std::pair<const char *, std::function<void(PendingResolve &)>>> changes = {
        {"beforeCapture", [](PendingResolve &p) { p.beforeCapture = std::make_shared<const GameStateSnapshot>(); }},
        {"enterPayBefore", [](PendingResolve &p) { p.enterPayBefore = true; }},
        {"spec.hidesSource", [](PendingResolve &p) { p.spec.hidesSource = true; }},
        {"option minAmount", [](PendingResolve &p) { p.spec.options.first().minAmount = 1; }},
    };
    EXPECT_TRUE(gamestate::rsame(base, PendingResolve(base)));
    for (const auto &[what, change] : changes) {
        PendingResolve changed = base;
        change(changed);
        EXPECT_FALSE(gamestate::rsame(base, changed)) << what;
    }
}

TEST_F(GameStateSnapshotTest, ManaRecordEditedInPlaceIsNotTheSameState)
{
    ManaState a;
    ManaRecord record;
    record.kind = ManaRecord::PayCost;
    record.serial = ++a.actionsRecorded;
    a.history << record;
    const ManaState shared = a; // an untouched copy shares the list
    EXPECT_TRUE(a == shared);
    ManaState b = a;
    b.history.first().tappedNoted = true; // same size, same serial, one field changed
    EXPECT_FALSE(a == b);
    // riderAsked follows the rider token, not undo (rsame(ManaRecord)): flipping it alone is the same state.
    ManaState asked = a;
    asked.history.first().riderAsked = true;
    EXPECT_TRUE(a == asked);
    ManaState c = a;
    c.history.detach(); // a copy that no longer shares the list but holds the same records
    EXPECT_TRUE(a == c);
}

TEST_F(GameStateSnapshotTest, ManaRecordEditedInPlaceByALaterCommandIsRestored)
{
    Server_Player *p = players[0];
    const int p0 = p->getPlayerId();
    ManaState state = GameStateSnapshot::capture(game).players.value(p0).mana;
    ManaRecord rider;
    rider.kind = ManaRecord::PayCost;
    rider.cardId = 42;
    rider.riderTokenId = 42;
    rider.tappedNoted = true;
    rider.serial = ++state.actionsRecorded;
    state.history << rider;
    gamestate::Access::restoreMana(*p, state, nullptr);

    // markRiderAsked edits the record too, but its flag says whether the rider's question is open, which undo must not
    // put back (T8148MisfiledRulesTest.UndoIsRefusedOnceTheRidersScryHasShownACard): no change for the diff.
    const GameStateSnapshot beforeAsked = GameStateSnapshot::capture(game);
    p->markRiderAsked(42, true);
    const GameStateSnapshot afterAsked = GameStateSnapshot::capture(game);
    EXPECT_TRUE(beforeAsked.sameAs(afterAsked));
    EXPECT_TRUE(GameStateDelta::diff(beforeAsked, afterAsked).isEmpty());
    p->markRiderAsked(42, false);

    roundTrip([&] { p->clearTappedNote(42); }, "tapped note cleared");
    ManaState now = GameStateSnapshot::capture(game).players.value(p0).mana;
    ASSERT_EQ(now.history.size(), 1);
    EXPECT_TRUE(now.history.first().tappedNoted);
}

TEST_F(GameStateSnapshotTest, ReconcileMergesCardRulesStatePerField)
{
    Server_Card *card = put(players[0], ZoneNames::TABLE);
    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(const_cast<GameStateSnapshot &>(before));

    Server_CardState afterState = card->captureAll();
    afterState.rules.phasedOut = true;
    afterState.rules.activeFace = QStringLiteral("Back");
    afterState.rules.monstrous = true;
    afterState.rules.crewedEpoch = 3;
    afterState.rules.etbCountersApplied = true;
    card->restoreAll(afterState);
    const GameStateSnapshot after = GameStateSnapshot::capture(game);
    const GameStateDelta delta = GameStateDelta::diff(before, after);

    // Simulate a hand-written undo step that only reverted phasedOut and also wrote an unrelated rules field.
    Server_CardState stepped = card->captureAll();
    stepped.rules.phasedOut = false;
    stepped.rules.chosenColor = QStringLiteral("Red");
    card->restoreAll(stepped);

    QString reason;
    bool changed = false;
    ASSERT_TRUE(delta.reconcile(game, &reason, &after, &changed)) << reason.toStdString();
    EXPECT_TRUE(changed);
    const Server_CardState result = card->captureAll();
    EXPECT_FALSE(result.rules.phasedOut);
    EXPECT_TRUE(result.rules.activeFace.isEmpty());
    EXPECT_FALSE(result.rules.monstrous);
    EXPECT_EQ(result.rules.crewedEpoch, -1);
    EXPECT_FALSE(result.rules.etbCountersApplied);
    EXPECT_EQ(result.rules.chosenColor, QStringLiteral("Red"));
    game->snapshotRegistry().release(&before);
}

TEST_F(GameStateSnapshotTest, ReconcileMergesCardOfferStatePerField)
{
    Server_Card *source = put(players[0], ZoneNames::TABLE);
    Server_Card *token = put(players[0], ZoneNames::TABLE);
    token->setOfferedTrigger(0, source);
    token->setOfferedTriggerSvar(QStringLiteral("First"));
    token->setOfferedChosenPlayerId(1);
    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(const_cast<GameStateSnapshot &>(before));

    token->setOfferedTriggerSvar(QStringLiteral("Second"));
    token->setOfferedChosenPlayerId(2);
    const GameStateSnapshot after = GameStateSnapshot::capture(game);
    const GameStateDelta delta = GameStateDelta::diff(before, after);

    // Simulate a hand-written undo step that only reverted offeredTriggerSvar.
    token->setOfferedTriggerSvar(QStringLiteral("First"));

    QString reason;
    bool changed = false;
    ASSERT_TRUE(delta.reconcile(game, &reason, &after, &changed)) << reason.toStdString();
    EXPECT_TRUE(changed);
    EXPECT_EQ(token->getOfferedTriggerSvar(), QStringLiteral("First"));
    EXPECT_EQ(token->offer().offeredChosenPlayerId, 1);
    game->snapshotRegistry().release(&before);
}

TEST_F(GameStateSnapshotTest, ReconcileMergesPlayPermissionBookPerField)
{
    Server_Card *card = put(players[0], ZoneNames::EXILE);
    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    hold(const_cast<GameStateSnapshot &>(before));

    serverrules::PlayPermission grant;
    grant.playerId = players[0]->getPlayerId();
    grant.cardPlayerId = players[0]->getPlayerId();
    grant.zone = QString::fromLatin1(ZoneNames::EXILE);
    grant.cardId = card->getId();
    grant.card = card;
    grant.cardZoneChanges = card->getZoneChanges();
    game->getPlayBook().add(grant);
    const GameStateSnapshot after = GameStateSnapshot::capture(game);
    const GameStateDelta delta = GameStateDelta::diff(before, after);

    // Mutate spendOffers (via playPermissionsOf) and live limit bookkeeping after `after`, leaving grants untouched.
    rules::CardScriptLibrary emptyLibrary;
    (void)serverrules::playPermissionsOf(game, emptyLibrary, players[0]->getPlayerId());
    const int laterGroup = game->getPlayBook().liveLimitGroup(QStringLiteral("later-static"), 1);
    ASSERT_TRUE(game->getPlayBook().castPermittedOf(players[0]->getPlayerId(), card));
    const GameStateSnapshot afterQuery = GameStateSnapshot::capture(game);

    QString reason;
    ASSERT_TRUE(delta.reconcile(game, &reason, &afterQuery)) << reason.toStdString();
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
    EXPECT_TRUE(game->getPlayBook().castPermittedOf(players[0]->getPlayerId(), card));
    EXPECT_EQ(game->getPlayBook().liveLimitGroup(QStringLiteral("later-static"), 1), laterGroup);
    game->snapshotRegistry().release(&before);
}

TEST_F(GameStateSnapshotTest, ReconcileRefusesExternallyMovedCardAndStaleArrow)
{
    Server_Player *p = players[0];
    Server_Card *card = put(p, ZoneNames::TABLE);
    Server_Card *hidden = put(p, ZoneNames::TABLE);
    hidden->setFaceDown(true);

    // Face-up card modified by the delta, then moved to graveyard after the record.
    {
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        tap(p, card);
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);
        moveTo(p, card, ZoneNames::GRAVE);
        ASSERT_EQ(card->getZone(), p->getZones().value(ZoneNames::GRAVE));

        QString reason;
        bool changed = true;
        EXPECT_FALSE(delta.reconcile(game, &reason, nullptr, &changed));
        EXPECT_FALSE(changed);
        EXPECT_TRUE(reason.contains(QStringLiteral("moved"))) << reason.toStdString();
        EXPECT_EQ(card->getZone(), p->getZones().value(ZoneNames::GRAVE));
        game->snapshotRegistry().release(&before);
    }

    // Face-down card moved after the record: refusal must not leak its name.
    {
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        tap(p, hidden);
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);
        moveTo(p, hidden, ZoneNames::GRAVE);
        hidden->setFaceDown(true);

        QString reason;
        EXPECT_FALSE(delta.reconcile(game, &reason));
        EXPECT_TRUE(reason.contains(QStringLiteral("moved"))) << reason.toStdString();
        EXPECT_FALSE(reason.contains(hidden->getName())) << reason.toStdString();
        game->snapshotRegistry().release(&before);
    }

    // Arrow whose target moved to another zone after the record.
    {
        Server_Card *src = put(p, ZoneNames::TABLE);
        Server_Card *dst = put(p, ZoneNames::TABLE);
        auto *arrow = new Server_Arrow(1, src, dst, color(), 0, 0);
        p->addArrow(arrow);
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        ASSERT_TRUE(p->deleteArrow(1));
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);
        moveTo(p, dst, ZoneNames::GRAVE);

        QString reason;
        EXPECT_FALSE(delta.reconcile(game, &reason));
        EXPECT_TRUE(reason.contains(QStringLiteral("arrow"))) << reason.toStdString();
        EXPECT_TRUE(p->getArrows().isEmpty());
        game->snapshotRegistry().release(&before);
    }

    // Untouched bystander whose only diff was grid layout (coord_x) does not block reconcile after moving.
    {
        Server_Card *bystander = put(p, ZoneNames::TABLE);
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        bystander->setCoords(bystander->getX() + 3, bystander->getY());
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);
        moveTo(p, bystander, ZoneNames::GRAVE);

        QString reason;
        EXPECT_TRUE(delta.reconcile(game, &reason)) << reason.toStdString();
        EXPECT_EQ(bystander->getZone(), p->getZones().value(ZoneNames::GRAVE));
        game->snapshotRegistry().release(&before);
    }
}

TEST_F(GameStateSnapshotTest, ApplyKeepsNextCardIdAboveLiveCards)
{
    Server_Player *p = players[0];
    const int p0 = p->getPlayerId();
    const GameStateSnapshot before = GameStateSnapshot::capture(game);
    const int beforeNextId = before.players.value(p0).ap.nextCardId;
    (void)p->newCardId();
    const GameStateSnapshot after = GameStateSnapshot::capture(game);
    const GameStateDelta delta = GameStateDelta::diff(before, after);
    ASSERT_TRUE(delta.players.contains(p0));
    ASSERT_TRUE(delta.players.value(p0).ap.has_value());
    EXPECT_EQ(delta.players.value(p0).ap->nextCardId, beforeNextId);

    // A newer card created after the delta stays alive; apply() must not drop nextCardId to or below its id.
    Server_Card *kept = makeToken(p);
    ASSERT_NE(kept, nullptr);
    ASSERT_GE(kept->getId(), beforeNextId);

    QString why;
    ASSERT_TRUE(delta.apply(game, &why)) << why.toStdString();
    const int allocated = p->newCardId();
    EXPECT_GT(allocated, kept->getId());
}

TEST_F(GameStateSnapshotTest, ReconcileRestoresStackOrderAfterSetStackSlot)
{
    const auto makeStackOffer = [](Server_Player *player, const char *name) -> Server_Card * {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::STACK);
        cmd.set_card_name(name);
        cmd.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    };
    const auto stackIds = [](const Server_Game *g) {
        QList<int> ids;
        for (const StackRef &ref : g->stack().getStackOrder()) {
            ids.append(ref.cardId);
        }
        return ids;
    };

    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *below = put(p0, ZoneNames::STACK);
    (void)put(p0, ZoneNames::STACK);
    Server_Card *spell = p0->getZones().value(ZoneNames::STACK)->getCards().first();
    ASSERT_NE(spell, below);
    ASSERT_EQ(stackIds(game), (QList<int>{below->getId(), spell->getId()}));

    // Subcase 1: no later stack object; offer token left for reconcile is removed from both STACK and stackOrder.
    {
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        moveTo(p0, spell, ZoneNames::GRAVE);
        Server_Card *offer = makeStackOffer(p1, "Room Offer");
        ASSERT_NE(offer, nullptr);
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);
        game->flushRulesState();

        // Simulate CardEffectResolver::undo(): restore spell and call setStackSlot() before reconcile runs.
        const GameStateSnapshot beforeSteps = GameStateSnapshot::capture(game);
        moveTo(p0, spell, ZoneNames::STACK);
        game->stack().setStackSlot(p0->getPlayerId(), spell->getId(), 1);
        ASSERT_EQ(stackIds(game), (QList<int>{below->getId(), spell->getId(), offer->getId()}));

        QString reason;
        ASSERT_TRUE(delta.reconcile(game, &reason, &beforeSteps)) << reason.toStdString();
        EXPECT_EQ(stackIds(game), (QList<int>{below->getId(), spell->getId()}));
        EXPECT_TRUE(p1->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
        game->snapshotRegistry().release(&before);
    }

    // Subcase 2: a newer spell cast above the offer stays above the restored spell after reconcile.
    {
        GameStateSnapshot before = GameStateSnapshot::capture(game);
        hold(before);
        moveTo(p0, spell, ZoneNames::GRAVE);
        Server_Card *offer = makeStackOffer(p1, "Reflexive Offer");
        ASSERT_NE(offer, nullptr);
        const GameStateSnapshot after = GameStateSnapshot::capture(game);
        const GameStateDelta delta = GameStateDelta::diff(before, after);

        (void)put(p1, ZoneNames::STACK);
        Server_Card *newer = p1->getZones().value(ZoneNames::STACK)->getCards().first();
        ASSERT_NE(newer, offer);
        game->flushRulesState();

        const GameStateSnapshot beforeSteps = GameStateSnapshot::capture(game);
        moveTo(p0, spell, ZoneNames::STACK);
        game->stack().setStackSlot(p0->getPlayerId(), spell->getId(), 1);
        ASSERT_EQ(stackIds(game), (QList<int>{below->getId(), spell->getId(), offer->getId(), newer->getId()}));

        QString reason;
        ASSERT_TRUE(delta.reconcile(game, &reason, &beforeSteps)) << reason.toStdString();
        EXPECT_EQ(stackIds(game), (QList<int>{below->getId(), spell->getId(), newer->getId()}));
        EXPECT_EQ(p1->getZones().value(ZoneNames::STACK)->getCards(), (QList<Server_Card *>{newer}));
        game->snapshotRegistry().release(&before);
    }
}
