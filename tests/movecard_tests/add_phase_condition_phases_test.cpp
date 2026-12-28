/** @file add_phase_condition_phases_test.cpp
 *  @brief `ConditionPhases$` on AddPhase: the support check (including an unknown name), the resolve-time gate in
 *         main 1, main 2 and combat (a false condition does nothing and the rest of the chain still runs) and undo.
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"Test Add Main", "Name:Test Add Main\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
                      "ConditionPhases$ Main1,Main2 | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Test Add Bad", "Name:Test Add Bad\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
                     "ConditionPhases$ Main1,Bogus\n"},
    {"Test Add Plain Main", "Name:Test Add Plain Main\nManaCost:1\nTypes:Sorcery\nA:SP$ AddPhase | "
                            "ExtraPhase$ Combat | ConditionPhases$ Main\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Add Main", "Test Add Bad", "Test Add Plain Main"}) {
        for (int copy = 0; copy < 4; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionPhasesTest : public ::testing::Test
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

int handSize(Server_Player *player)
{
    return player->getZones().value(ZoneNames::HAND)->getCards().size();
}

} // namespace

TEST_F(ConditionPhasesTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Combat | ConditionPhases$ Main1,Main2")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Combat | ConditionPhases$ Main1")),
              QStringList{});
    const QStringList unknown =
        checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Combat | ConditionPhases$ Main1,Bogus"));
    EXPECT_TRUE(unknown.contains("param:AddPhase.ConditionPhases"));
    // Plain "Main" means both main phases (automated by #1757).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddPhase | ExtraPhase$ Combat | ConditionPhases$ Main")),
              QStringList{});
}

TEST_F(ConditionPhasesTest, AddsInMainOneAndRunsTheRestOfTheChain)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain1);
    const int hand = handSize(caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Main", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    EXPECT_EQ(handSize(caster), hand + 1);
}

TEST_F(ConditionPhasesTest, AddsInMainTwo)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Main", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
}

TEST_F(ConditionPhasesTest, DoesNothingInCombatButTheChainStillRuns)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kBeginCombat);
    const int hand = handSize(caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Main", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
    EXPECT_EQ(handSize(caster), hand + 1);
}

TEST_F(ConditionPhasesTest, UndoRemovesTheQueuedPhase)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Main", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

TEST_F(ConditionPhasesTest, UnknownPhaseNameStaysManual)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain1);
    GameEventStorage ges;
    resolve(caster, put(caster, "Test Add Bad", ZoneNames::STACK), ges);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);
}

// Plain "Main" holds in either main phase (automated by #1757).
TEST_F(ConditionPhasesTest, PlainMainHoldsInBothMainPhases)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    game->setActivePhase(kMain2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Add Plain Main", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
}
