/** @file t8_782_addphase_forms_test.cpp
 *  @brief `BeforeFirstPostCombatMainEnd$` on AddPhase (World at War shape): support check and the resolve gate.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

// The phase-name vocabulary from libcockatrice/rules/effects/add_phase.h, spelled out for readability.
constexpr int kMain1 = 3;
constexpr int kBeginCombat = 4;
constexpr int kMain2 = 9;

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
        for (const GameEvent &ev : container.event_list()) {
            if (ev.HasExtension(Event_GameStateChanged::ext)) {
                stateEvents.append(ev.GetExtension(Event_GameStateChanged::ext));
            }
        }
    }
    QList<Event_GameStateChanged> stateEvents;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"Test World War", "Name:Test World War\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
                       "AfterPhase$ Main2 | FollowedBy$ Main2 | BeforeFirstPostCombatMainEnd$ True\n"},
    {"Test Extra End", "Name:Test Extra End\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ End of Turn | "
                       "AfterPhase$ End of Turn\n"},
    {"Test First End", "Name:Test First End\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ End of Turn | "
                       "AfterPhase$ End of Turn | ConditionCheckSVar$ X | ConditionSVarCompare$ LT1\n"
                       "SVar:X:Count$FinishedEndOfTurnsThisTurn\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test World War", "Test Extra End", "Test First End"}) {
        for (int copy = 0; copy < 4; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8782Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(T8782Test, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "SP$ AddPhase | ExtraPhase$ Combat | FollowedBy$ Main2 | ";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + "AfterPhase$ Main2 | BeforeFirstPostCombatMainEnd$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(base + "AfterPhase$ Main2 | BeforeFirstPostCombatMainEnd$ False"))
                    .contains("param:AddPhase.BeforeFirstPostCombatMainEnd"));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(base + "AfterPhase$ EndCombat | BeforeFirstPostCombatMainEnd$ True"))
            .contains("param:AddPhase.BeforeFirstPostCombatMainEnd"));
}

TEST_F(T8782Test, QueuesAfterMainTwoFromMainOneAndMainTwo)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    for (int phase : {kMain1, kMain2}) {
        game->setActivePhase(phase);
        GameEventStorage ges;
        const int before = game->getExtraPhaseQueueSize();
        ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
        EXPECT_EQ(game->getExtraPhaseQueueSize(), before + 1);
    }
}

TEST_F(T8782Test, DoesNothingAfterMainTwoHasEnded)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(T8782Test, UndoRemovesTheQueuedPhase)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(T8782Test, DoesNothingInExtraCombatAfterMainTwoEnded)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain2);
    game->setActivePhase(kBeginCombat); // an extra combat after the first postcombat main phase ended
    ASSERT_TRUE(game->hasMainTwoEndedThisTurn());
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

// Y'shtola Rhul: an AddPhase after the end step gives the turn a second end step before the turn changes.
TEST_F(T8782Test, ExtraEndStepRunsBeforeTheTurnChanges)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    game->passTurn(); // the first end step ends: the extra one begins instead of the next turn
    EXPECT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(game->getActivePlayer(), active);
    EXPECT_EQ(game->getActivePhase(), 10);
    game->passTurn(); // the extra end step ends: the turn changes
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(T8782Test, ExtraEndStepViaPassTurn)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(game->getActivePhase(), 10);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
}

TEST_F(T8782Test, UndoTakesBackTheExtraEndStep)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
}

TEST_F(T8782Test, OnlyTheFirstEndStepAddsAnother)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test First End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    game->passTurn();
    ASSERT_EQ(game->getTurnNumber(), turn);
    // In the extra end step the count is 1: the same text adds nothing.
    ASSERT_EQ(resolve(caster, put(caster, "Test First End", ZoneNames::STACK), ges), Response::RespOk);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
}

// A copied Y'shtola Rhul trigger queues two extra end steps: both run before the turn changes.
TEST_F(T8782Test, TwoQueuedExtraEndStepsBothRun)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 2);
    game->passTurn(); // the first extra end step
    ASSERT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(game->getActivePhase(), 10);
    game->passTurn(); // the second extra end step
    EXPECT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(game->getActivePhase(), 10);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

// The active player conceding during the first end step gets no extra end step: play goes straight to the next turn.
TEST_F(T8782Test, NoExtraEndStepForAConcededActivePlayer)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    ResponseContainer rc(0);
    ASSERT_EQ(caster->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_NE(game->getActivePhase(), 11);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

// Mana made in one end step is gone before the next one begins (CR 500.4).
TEST_F(T8782Test, ManaEmptiesBetweenTheEndSteps)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    const int green = ManaTapper::counterIdFor(caster, QChar('G'));
    ASSERT_GE(green, 0);
    const auto pool = [&] { return caster->getCounters().value(green)->getCount(); };
    ASSERT_TRUE(caster->getCounters().value(green)->setCount(3));
    game->passTurn(); // first end step -> extra end step
    ASSERT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(pool(), 0);
    ASSERT_TRUE(caster->getCounters().value(green)->setCount(2));
    game->passTurn(); // extra end step -> second extra end step
    ASSERT_EQ(game->getTurnNumber(), turn);
    EXPECT_EQ(game->getActivePhase(), 10);
    EXPECT_EQ(pool(), 0);
}

// Two copies queued after the postcombat main phase: the first extra combat still returns to its own Main 2 before the
// second one begins (the chain does not drop FollowedBy).
TEST_F(T8782Test, TwoQueuedExtraCombatsKeepTheirFollowingMain)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(resolve(caster, put(caster, "Test World War", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 2);
    game->setActivePhase(kMain2 + 1); // leaving Main 2: the first extra combat begins
    EXPECT_EQ(game->getActivePhase(), kBeginCombat);
    game->setActivePhase(8 + 1); // leaving its end of combat: the main phase that follows, not the second combat
    EXPECT_EQ(game->getActivePhase(), kMain2);
    game->setActivePhase(kMain2 + 1); // leaving that main phase: the second extra combat
    EXPECT_EQ(game->getActivePhase(), kBeginCombat);
}

// EndTurn (CR 723) during the end step goes to cleanup: no extra end step, and the queued one is dropped.
TEST_F(T8782Test, EndTurnDuringTheEndStepGivesNoExtraEndStep)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    game->endTurnToCleanup();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

// A duty made in the first end step is kept for the extra end step that actually begins; the step's bookkeeping starts
// over only then.
TEST_F(T8782Test, DutyMadeInTheFirstEndStepWaitsForTheExtraOne)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    EndStepDuty duty;
    duty.playerId = active;
    duty.creatorId = active;
    game->addEndStepDuty(duty);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    ASSERT_TRUE(game->getEndStepDuties().first().madeInEndStep);
    game->passTurn();
    ASSERT_EQ(game->getTurnNumber(), turn);
    // The extra end step began: the duty was due in it and has run.
    EXPECT_EQ(game->getEndStepDuties().size(), 0);
}

// An extra end step that a skip takes away never begins: the duty made in the first end step is not due early and
// is not lost, and the turn passes on.
TEST_F(T8782Test, SkippedExtraEndStepKeepsTheFirstEndStepsDuty)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *caster = players[active];
    const int turn = game->getTurnNumber();
    game->setActivePhase(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Extra End", ZoneNames::STACK), ges), Response::RespOk);
    EndStepDuty duty;
    duty.playerId = active;
    duty.creatorId = active;
    game->addEndStepDuty(duty);
    game->addPhaseSkip(active, 10, 10, Server_Game::PhaseSkipSpan::NextOneThisTurn);
    game->passTurn();
    EXPECT_EQ(game->getTurnNumber(), turn + 1);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
}
