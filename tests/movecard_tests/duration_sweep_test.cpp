/** @file duration_sweep_test.cpp
 *  @brief Duration sweep: several kinds of timed effects ending together, in a pinned order with pinned notices.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

constexpr int kExiled = Event_GameLogNotice::ALT_CAST_EXILED;
constexpr int kCleared = Event_GameLogNotice::EOT_BUFFS_CLEARED;
constexpr int kEnded = Event_GameLogNotice::EFFECT_STATICS_ENDED;
constexpr int kControl = Event_GameLogNotice::CONTROL_CHANGED;
const QList<int> kWatched{kExiled, kCleared, kEnded, kControl};

using movecard_test::LowestRng;

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (kWatched.contains(int(notice.notice_type()))) {
                    notices.append({int(notice.notice_type()), int(notice.value())});
                    reasons.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<QPair<int, int>> notices; ///< the watched notices in the order they came: type and value
    QStringList reasons;
};

using movecard_test::ScriptedServer;
const char *kScripts[][2] = {
    {"eot", "Name:Test Eot\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ Exile\n"},
    {"phoenix",
     "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:R\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigDraw "
     "| TriggerDescription$ When this leaves the battlefield, draw a card.\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"loan", "Name:Test Loan\nManaCost:1\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT\n"},
    {"combatx",
     "Name:Test CombatX\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | AtEOT$ ExileCombat\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Eot", "Test Phoenix", "Test Loan", "Test CombatX", "Test Bear"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationSweepTest : public movecard_test::MoveCardTestBase<3, LowestRng, RecordingUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addTokenScript(
            "w_1_1_soldier", "Name:Soldier Token\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\nColors:white\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate});
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(game->turn().getActivePlayer(), 0);
    }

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Casts @p name for @p player and returns the token it made.
    Server_Card *cast(Server_Player *player, const char *name)
    {
        Server_Card *spell = put(player, QString::fromLatin1(name), ZoneNames::STACK);
        EXPECT_EQ(resolve(player, spell), Response::RespOk);
        return tokens(player).isEmpty() ? nullptr : tokens(player).last();
    }

    static QList<Server_Card *> tokens(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == QLatin1String("w_1_1_soldier")) {
                result.append(card);
            }
        }
        return result;
    }
    static int tokenCount(Server_Player *player)
    {
        return tokens(player).size();
    }
    int duties() const
    {
        return game->getEndStepDuties().size();
    }
    void advance(int turns)
    {
        for (int i = 0; i < turns; ++i) {
            game->turn().nextTurn();
        }
    }
    Server_CardZone *zoneOf(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone);
    }
    /// Player 0 puts the Phoenix in the graveyard and unearths it without paying.
    Server_Card *unearthPhoenix()
    {
        Server_Card *card = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::GRAVE);
        cmd.set_unearth(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(card->getZone(), zoneOf(0, ZoneNames::TABLE));
        return card;
    }
    /// @p caster takes control of @p target with the spell @p name.
    void steal(Server_Player *caster, const char *name, const Server_Card *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(caster, spell), Response::RespOk);
        ASSERT_EQ(target->getZone(), caster->getZones().value(ZoneNames::TABLE));
    }

    using Duration = serverrules::Duration;
    void buff(const Server_Card *card, int power, const Duration &duration)
    {
        EndOfTurnBuff entry;
        entry.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        entry.targetCardId = card->getId();
        entry.addPower = power;
        entry.sourceName = QStringLiteral("test");
        entry.duration = duration;
        effecthandlers::addBuffsRecordedByCaller(game, {entry});
    }
    void effect(const Server_Card *card, int controller, const Duration &duration)
    {
        EffectStatic entry;
        entry.controllerId = controller;
        entry.sourcePlayerId = card->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = card->getId();
        entry.duration = duration;
        game->addEffectStatic(entry);
    }
    QList<int> powers() const
    {
        QList<int> result;
        for (const EndOfTurnBuff &entry : game->buffs().getEotBuffs()) {
            result.append(entry.addPower);
        }
        std::sort(result.begin(), result.end());
        return result;
    }
    using Notices = QList<QPair<int, int>>;
};

} // namespace

TEST_F(DurationSweepTest, EverythingThatEndsWithTheTurnEndsInOrder)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *lent = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *phoenix = unearthPhoenix(); // its haste goes with it, before the buffs are counted
    ASSERT_NE(cast(players[0], "Test Eot"), nullptr);
    steal(players[0], "Test Loan", lent);
    buff(bear, 1, Duration());
    buff(bear, 2, Duration::endOfCombat());
    buff(bear, 3, Duration::untilEndOfTurnOf(0, -1));
    buff(bear, 4, Duration::untilEndOfTurnOf(1, -1));
    buff(bear, 5, Duration::untilTurnOf(1));
    buff(bear, 6, Duration::untilTurnOf(2));
    buff(bear, 7, Duration::permanent());
    effect(bear, 0, Duration());
    effect(bear, 0, Duration::endOfCombat());
    effect(bear, 1, Duration::untilTurnOf(1));
    effect(bear, 0, Duration::permanent());
    uis[0]->notices.clear();

    advance(1); // straight to player 1's turn: the end step is skipped

    const Notices expected{{kExiled, 0}, {kCleared, 3}, {kEnded, 2}, {kEnded, 2}, {kControl, 1}};
    EXPECT_EQ(uis[0]->notices, expected) << "unearth, buffs, effects, until that player's turn, control";
    EXPECT_EQ(phoenix->getZone(), zoneOf(0, ZoneNames::EXILE));
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(lent->getZone(), zoneOf(1, ZoneNames::TABLE));
    EXPECT_EQ(powers(), (QList<int>{4, 6, 7}));
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(duties(), 0);
}

TEST_F(DurationSweepTest, TheEndOfCombatEndsOnlyWhatLastsUntilThen)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->turn().setActivePhase(5);
    ASSERT_NE(cast(players[0], "Test CombatX"), nullptr);
    buff(bear, 1, Duration());
    buff(bear, 2, Duration::endOfCombat());
    buff(bear, 3, Duration::untilTurnOf(1));
    effect(bear, 0, Duration::endOfCombat());
    effect(bear, 0, Duration());
    uis[0]->notices.clear();

    game->turn().setActivePhase(8);
    EXPECT_EQ(tokenCount(players[0]), 0) << "the delayed trigger runs as the step begins";
    EXPECT_TRUE(uis[0]->notices.isEmpty()) << "effects last until the phase ends (CR 500.5a)";
    game->turn().setActivePhase(9);
    EXPECT_EQ(uis[0]->notices, (Notices{{kEnded, 2}})) << "one notice for the effect and the buff";
    EXPECT_EQ(powers(), (QList<int>{1, 3}));
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(DurationSweepTest, ASkippedSeatEndsItsEffectsInTheSameNotices)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, Duration());
    buff(bear, 2, Duration::untilEndOfTurnOf(1, -1));
    buff(bear, 3, Duration::untilTurnOf(1));
    buff(bear, 4, Duration::untilTurnOf(2));
    buff(bear, 5, Duration::permanent());
    game->removeParticipant(players[1], Event_Leave::OTHER);
    uis[0]->notices.clear();

    advance(1);

    ASSERT_EQ(game->turn().getActivePlayer(), 2);
    EXPECT_EQ(uis[0]->notices, (Notices{{kCleared, 2}, {kEnded, 2}})) << "CR 800.4m, not one notice per seat";
    EXPECT_EQ(powers(), (QList<int>{5}));
}

TEST_F(DurationSweepTest, NothingDueSaysNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, Duration::permanent());
    effect(bear, 0, Duration::permanent());
    uis[0]->notices.clear();
    game->turn().setActivePhase(8);
    game->turn().setActivePhase(9);
    advance(1);
    EXPECT_TRUE(uis[0]->notices.isEmpty());
    EXPECT_EQ(powers(), (QList<int>{1}));
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(DurationSweepTest, WithoutAutomationEffectsEndSilently)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, Duration());
    buff(bear, 2, Duration::untilTurnOf(1));
    buff(bear, 3, Duration::permanent());
    effect(bear, 0, Duration());
    uis[0]->notices.clear();
    advance(1);
    EXPECT_TRUE(uis[0]->notices.isEmpty());
    EXPECT_EQ(powers(), (QList<int>{3}));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
