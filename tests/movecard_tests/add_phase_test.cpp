/** @file add_phase_test.cpp
 *  @brief Tests for `DB$/SP$ AddPhase` (API-ADD-PHASE): the extra-phase queue's redirect at `Server_Game::
 *         setActivePhase`, `NumPhases$` multi-copy, a whole extra combat, `FollowedBy$`, `ConditionPlayerTurn$`,
 *         undo and the queue clearing on turn change.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The phase-name vocabulary from libcockatrice/rules/effects/add_phase.h, spelled out for readability.
constexpr int kUntap = 0;
constexpr int kUpkeep = 1;
constexpr int kDraw = 2;
constexpr int kMain1 = 3;
constexpr int kBeginCombat = 4;
constexpr int kEndCombat = combat::LAST_PHASE; // 8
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
    {"Test Add Upkeep", "Name:Test Add Upkeep\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Upkeep | "
                        "AfterPhase$ EndCombat | NumPhases$ 1\n"},
    {"Test Add Condition True",
     "Name:Test Add Condition True\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Upkeep | "
     "ConditionPlayerTurn$ True\n"},
    {"Test Add Delayed", "Name:Test Add Delayed\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
                         "ExtraPhaseDelayedTrigger$ DBDelTrig\n"},
    {"Test Add Static Untap",
     "Name:Test Add Static Untap\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
     "ExtraPhaseDelayedTrigger$ Del | ExtraPhaseDelayedTriggerExecute$ Run\n"
     "SVar:Del:Mode$ Phase | Static$ True | Phase$ BeginCombat\nSVar:Run:DB$ UntapAll | ValidCards$ "
     "Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Add Upkeep", "Test Add Condition True", "Test Add Delayed", "Test Add Static Untap"}) {
        for (int copy = 0; copy < 3; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AddPhaseTest : public ::testing::Test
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
        resolveFromUnder(player, cmd.card_id(), ges);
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

TEST_F(AddPhaseTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Combat | AfterPhase$ EndCombat")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Bogus")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("AddPhase")), nullptr);
}

TEST_F(AddPhaseTest, StaticDelayedTriggerRunsAsTheExtraCombatBegins)
{
    startGame();
    game->setActivePhase(kMain1);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Add Static Untap", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    bear->setTapped(true);
    EXPECT_TRUE(bear->getTapped()); // nothing happens until the extra combat begins

    game->setActivePhase(kBeginCombat); // leaving Main1: the inserted combat
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(AddPhaseTest, QueuedExtraPhaseRedirectsLeavingAfterPhaseThenResumes)
{
    startGame();
    game->setActivePhase(kEndCombat);
    const int id = game->addExtraPhase(kEndCombat, kUpkeep, kUpkeep, -1, 1);
    EXPECT_FALSE(game->extraPhaseStarted(id));

    game->setActivePhase(kMain2); // leaving EndCombat forward: redirected to the inserted Upkeep
    EXPECT_EQ(game->getActivePhase(), kUpkeep);
    EXPECT_TRUE(game->extraPhaseStarted(id));
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);

    game->setActivePhase(kDraw); // leaving the inserted Upkeep forward: resumes where EndCombat was headed
    EXPECT_EQ(game->getActivePhase(), kMain2);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(AddPhaseTest, NumPhasesInsertsEveryCopyBeforeResuming)
{
    startGame();
    game->setActivePhase(kEndCombat);
    game->addExtraPhase(kEndCombat, kUpkeep, kUpkeep, -1, 2);

    game->setActivePhase(kMain2);
    EXPECT_EQ(game->getActivePhase(), kUpkeep); // 1st copy
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);

    game->setActivePhase(kDraw);
    EXPECT_EQ(game->getActivePhase(), kUpkeep); // 2nd copy
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);

    game->setActivePhase(kDraw);
    EXPECT_EQ(game->getActivePhase(), kMain2); // both used: resume
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(AddPhaseTest, ExtraCombatPhaseCoversDeclareAttackersThroughEndOfCombat)
{
    startGame();
    game->setActivePhase(kEndCombat);
    game->addExtraPhase(kEndCombat, kBeginCombat, kEndCombat, -1, 1);

    game->setActivePhase(kMain2); // leaving EndCombat forward: redirected into the extra combat
    EXPECT_EQ(game->getActivePhase(), kBeginCombat);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);

    // Driving through the extra combat's own steps is ordinary phase advance (no redirect mid-combat).
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    EXPECT_EQ(game->getActivePhase(), combat::DECLARE_ATTACKERS_PHASE);
    game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
    EXPECT_EQ(game->getActivePhase(), combat::DECLARE_BLOCKERS_PHASE);
    game->setActivePhase(kEndCombat - 1);
    EXPECT_EQ(game->getActivePhase(), kEndCombat - 1);
    game->setActivePhase(kEndCombat);
    EXPECT_EQ(game->getActivePhase(), kEndCombat);

    game->setActivePhase(kMain2); // leaving the extra combat's EndCombat forward: resumes at the original Main2
    EXPECT_EQ(game->getActivePhase(), kMain2);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(AddPhaseTest, FollowedByOverridesTheResumePhase)
{
    startGame();
    game->setActivePhase(kEndCombat);
    game->addExtraPhase(kEndCombat, kUpkeep, kUpkeep, kMain1, 1);

    game->setActivePhase(kMain2);
    EXPECT_EQ(game->getActivePhase(), kUpkeep);
    game->setActivePhase(kDraw);
    EXPECT_EQ(game->getActivePhase(), kMain1); // FollowedBy$, not the captured Main2
}

TEST_F(AddPhaseTest, QueueIsClearedOnTurnChange)
{
    startGame();
    game->setActivePhase(kEndCombat);
    game->addExtraPhase(kEndCombat, kUpkeep, kUpkeep, -1, 1);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    game->nextTurn();
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(AddPhaseTest, ResolvingAddPhaseQueuesAnEntryAndUndoRemovesIt)
{
    startGame();
    game->setActivePhase(kEndCombat);
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Upkeep", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);

    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);

    ASSERT_EQ(resolve(caster, put(caster, "Test Add Upkeep", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    game->setActivePhase(kMain2);
    EXPECT_EQ(game->getActivePhase(), kUpkeep);
}

TEST_F(AddPhaseTest, ConditionPlayerTurnGatesOnTheActivePlayer)
{
    startGame();
    const int first = game->getActivePlayer();
    const int other = (first + 1) % 3;
    GameEventStorage ges;

    ASSERT_EQ(resolve(players[first], put(players[first], "Test Add Condition True", ZoneNames::STACK), ges),
              Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1); // the caster is the active player: the condition holds

    ASSERT_EQ(resolve(players[other], put(players[other], "Test Add Condition True", ZoneNames::STACK), ges),
              Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1); // the caster isn't: no-op, like any other failed Condition*
}

TEST_F(AddPhaseTest, ExtraPhasesProtocolSyncAndFlushOnQueueAndRedirect)
{
    startGame();
    game->setActivePhase(kMain1);
    game->addExtraPhase(kMain1, kBeginCombat, kEndCombat, kMain2, 2);

    uis[0]->stateEvents.clear();
    game->sendGameStateToPlayers();
    ASSERT_FALSE(uis[0]->stateEvents.isEmpty());
    ASSERT_EQ(uis[0]->stateEvents.last().extra_phases_size(), 2);
    EXPECT_EQ(uis[0]->stateEvents.last().extra_phases(0), kBeginCombat);
    EXPECT_EQ(uis[0]->stateEvents.last().extra_phases(1), kBeginCombat);

    uis[0]->stateEvents.clear();
    game->flushRulesState();
    ASSERT_FALSE(uis[0]->stateEvents.isEmpty());
    EXPECT_EQ(uis[0]->stateEvents.last().extra_phases_size(), 2);

    uis[0]->stateEvents.clear();
    game->setActivePhase(kMain2); // redirects into copy 1; remaining becomes 1
    EXPECT_EQ(game->getActivePhase(), kBeginCombat);
    ASSERT_FALSE(uis[0]->stateEvents.isEmpty());
    ASSERT_EQ(uis[0]->stateEvents.last().extra_phases_size(), 1);
    EXPECT_EQ(uis[0]->stateEvents.last().extra_phases(0), kBeginCombat);

    uis[0]->stateEvents.clear();
    game->setActivePhase(kEndCombat);
    game->setActivePhase(kMain2); // enters copy 2; remaining becomes 0
    EXPECT_EQ(game->getActivePhase(), kBeginCombat);
    ASSERT_FALSE(uis[0]->stateEvents.isEmpty());
    EXPECT_EQ(uis[0]->stateEvents.last().extra_phases_size(), 0);
}

} // namespace
