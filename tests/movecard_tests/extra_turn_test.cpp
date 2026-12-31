/** @file extra_turn_test.cpp
 *  @brief Tests for AddTurn and SkipTurn (EXTRA-TURNS): the support check, extra turns taken most recent first, seat
 *         order resuming after the regular turn, skipped turns, undo, serialization and a leaving player.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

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
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_SetActivePlayer::ext)) {
                turnNumbers.append(event.GetExtension(Event_SetActivePlayer::ext).turn_number());
            }
        }
    }
    QList<unsigned> turnNumbers; ///< the turn number of each Event_SetActivePlayer received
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
    {"Test Sorcery Alpha", "Name:Test Sorcery Alpha\nManaCost:3 U U\nTypes:Sorcery\nA:SP$ AddTurn | NumTurns$ 1 "
                           "| SpellDescription$ Take an "
                           "extra turn after this one.\n"},
    {"Test Skip", "Name:Test Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipTurn | Defined$ You | NumTurns$ 1\n"},
    {"Test Delayed", "Name:Test Delayed\nManaCost:1\nTypes:Sorcery\nA:SP$ AddTurn | NumTurns$ 1 | "
                     "ExtraTurnDelayedTrigger$ DBDelTrig\n"},
    {"Test Untap Skip", "Name:Test Untap Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipPhase | Defined$ You | Step$ "
                        "Untap\n"},
    {"Test Main Skip", "Name:Test Main Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipPhase | Defined$ You | Phase$ Main "
                       "| Duration$ EndOfTurn\n"},
    {"Test Draw Skip", "Name:Test Draw Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipPhase | Defined$ You | Step$ Draw\n"},
    {"Test Combat Skip", "Name:Test Combat Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipPhase | Defined$ You | Phase$ "
                         "BeginCombat\n"},
    {"Test Savor", "Name:Test Savor\nManaCost:1 U U\nTypes:Sorcery\nA:SP$ AddTurn | NumTurns$ 1 | SkipUntap$ True | "
                   "SpellDescription$ Take an extra turn after this one. Skip the untap step of that turn.\n"},
    {"Test Moraug", "Name:Test Moraug\nManaCost:4 R R\nTypes:Sorcery\nA:SP$ AddPhase | ExtraPhase$ Combat | "
                    "ConditionPhases$ Main1,Main2 | ExtraPhaseDelayedTrigger$ DelTrig | "
                    "ExtraPhaseDelayedTriggerExecute$ RunUntap\n"
                    "SVar:DelTrig:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerDescription$ At the "
                    "beginning of that combat, untap all creatures you control.\n"
                    "SVar:RunUntap:DB$ UntapAll | ValidCards$ Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sorcery Alpha", "Test Skip", "Test Delayed", "Test Untap Skip", "Test Main Skip",
                             "Test Draw Skip", "Test Combat Skip", "Test Savor", "Test Moraug"}) {
        for (int copy = 0; copy < 3; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExtraTurnTest : public ::testing::Test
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

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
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

TEST_F(ExtraTurnTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddTurn | NumTurns$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ AddTurn | ValidTgts$ Player | NumTurns$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | Defined$ You | NumTurns$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | NumTurns$ 1 | SkipUntap$ True")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SkipTurn | NumTurns$ 2 | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SkipPhase | Defined$ You | Step$ Untap")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SkipPhase | Defined$ You | Phase$ Main")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ SkipPhase | Defined$ You | Step$ Upkeep")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | SkipUntap$ Sometimes")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | NumTurns$ Z")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig"))
            .isEmpty());
    for (const char *api : {"AddTurn", "SkipTurn"}) {
        EXPECT_NE(EffectHandlerRegistry::instance().find(QString::fromLatin1(api)), nullptr) << api;
    }
}

TEST_F(ExtraTurnTest, TriggeredTargetIsSupportedForSkipPhase)
{
    // Blinding Angel: the damage trigger names the damaged player, and Defined$ TriggeredTarget reads it.
    const rules::CardFace face =
        rules::CardScript::parse(
            "Name:Test Angel\nManaCost:3 W W\nTypes:Creature Angel\nPT:2/4\n"
            "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ "
            "TrigSkip | "
            "TriggerZones$ Battlefield | TriggerDescription$ That player skips their next combat phase.\n"
            "SVar:TrigSkip:DB$ SkipPhase | Defined$ TriggeredTarget | Phase$ BeginCombat\n")
            .faces[0];
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

TEST_F(ExtraTurnTest, ExtraTurnComesNextThenSeatOrderResumes)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Sorcery Alpha", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraTurnQueue(), QList<int>{first});
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), first); // the extra turn
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 1) % 3); // seat order resumes after the regular turn
}

TEST_F(ExtraTurnTest, TurnNumberCountsEveryTurnAndReachesClients)
{
    // TURN-NUMBER (webatrice#259): the first turn is 1 and every turn after it, an extra turn too, adds one. Clients
    // get it with each turn change and in every state snapshot, so a reconnect shows the right turn.
    startGame();
    EXPECT_EQ(game->getTurnNumber(), 1);
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Sorcery Alpha", ZoneNames::STACK), ges), Response::RespOk);
    game->nextTurn(); // the extra turn
    EXPECT_EQ(game->getTurnNumber(), 2);
    game->nextTurn();
    EXPECT_EQ(game->getTurnNumber(), 3);
    EXPECT_EQ(uis[0]->turnNumbers, (QList<unsigned>{1, 2, 3}));
}

TEST_F(ExtraTurnTest, MostRecentExtraTurnIsTakenFirst)
{
    startGame();
    const int first = game->getActivePlayer();
    const int other = (first + 1) % 3;
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[first], put(players[first], "Test Sorcery Alpha", ZoneNames::STACK), ges),
              Response::RespOk);
    ASSERT_EQ(resolve(players[other], put(players[other], "Test Sorcery Alpha", ZoneNames::STACK), ges),
              Response::RespOk);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), other); // added last, taken first (CR 500.7)
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), first);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), other); // regular order: the seat after `first`
}

TEST_F(ExtraTurnTest, UndoTakesTheExtraTurnBackUnlessItStarted)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Sorcery Alpha", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 1) % 3);
}

TEST_F(ExtraTurnTest, SkipTurnSkipsTheNextTurnAndUndoes)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Test Skip", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getTurnsToSkip(first), 1);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(game->getTurnsToSkip(first), 0);
    ASSERT_EQ(resolve(caster, put(caster, "Test Skip", ZoneNames::STACK), ges), Response::RespOk);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 1) % 3);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 2) % 3);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 1) % 3); // `first` skipped their turn
    EXPECT_EQ(game->getTurnsToSkip(first), 0);
}

TEST_F(ExtraTurnTest, SkippedExtraTurnIsLost)
{
    startGame();
    const int first = game->getActivePlayer();
    const int other = (first + 1) % 3;
    game->addExtraTurns(other, 1);
    game->addTurnsToSkip(other, 1);
    EXPECT_EQ(game->getExtraTurnQueue(), QList<int>{other});
    EXPECT_EQ(game->getTurnsToSkip(other), 1);
    game->nextTurn(); // the extra turn is skipped, then the regular order: `other` skips nothing more
    EXPECT_EQ(game->getActivePlayer(), other);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
}

TEST_F(ExtraTurnTest, UntapStepSkipGoesStraightToUpkeep)
{
    startGame();
    const int me = game->getActivePlayer();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Untap Skip", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getPhaseSkipCount(me), 1);

    game->setActivePlayer(me);
    EXPECT_EQ(game->getActivePhase(), 1) << "a skipped untap step goes straight to upkeep";
    EXPECT_EQ(game->getPhaseSkipCount(me), 0) << "the skip was used";

    game->setActivePlayer(me);
    EXPECT_EQ(game->getActivePhase(), 0) << "without a skip the untap step happens";
}

TEST_F(ExtraTurnTest, MainPhaseSkipCoversBothMainPhases)
{
    startGame();
    const int me = game->getActivePlayer();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Main Skip", ZoneNames::STACK), ges), Response::RespOk);

    game->setActivePhase(2);
    game->setActivePhase(3);
    EXPECT_EQ(game->getActivePhase(), 4) << "the first main phase is skipped";
    game->setActivePhase(8);
    game->setActivePhase(9);
    EXPECT_EQ(game->getActivePhase(), 10) << "the second main phase is skipped too";
    EXPECT_EQ(game->getPhaseSkipCount(me), 1) << "a whole-turn skip stays until the turn ends";
    EXPECT_NE(undoResolve(players[me]), Response::RespOk) << "it has skipped something";
}

TEST_F(ExtraTurnTest, UndoOfASkipRemovesItUntilItWasUsed)
{
    startGame();
    const int me = game->getActivePlayer();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Untap Skip", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getPhaseSkipCount(me), 1);
    ASSERT_EQ(undoResolve(players[me]), Response::RespOk);
    EXPECT_EQ(game->getPhaseSkipCount(me), 0);

    ASSERT_EQ(resolve(players[me], put(players[me], "Test Untap Skip", ZoneNames::STACK), ges), Response::RespOk);
    game->setActivePlayer(me); // the untap step uses it
    EXPECT_NE(undoResolve(players[me]), Response::RespOk);
}

TEST_F(ExtraTurnTest, AManualJumpPastDrawOrCombatUsesTheSkip)
{
    startGame();
    const int me = game->getActivePlayer();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Draw Skip", ZoneNames::STACK), ges), Response::RespOk);
    game->setActivePhase(1);
    game->setActivePhase(3); // past the draw step
    EXPECT_EQ(game->getPhaseSkipCount(me), 0) << "the draw step was passed, so its skip is used up";

    ASSERT_EQ(resolve(players[me], put(players[me], "Test Combat Skip", ZoneNames::STACK), ges), Response::RespOk);
    game->setActivePhase(9); // past the combat phase
    EXPECT_EQ(game->getActivePhase(), 9);
    EXPECT_EQ(game->getPhaseSkipCount(me), 0) << "the combat phase was passed, so its skip is used up";
}

TEST_F(ExtraTurnTest, SavorTheMomentStartsTheExtraTurnAtUpkeep)
{
    startGame();
    const int me = game->getActivePlayer();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Savor", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraTurnQueue(), QList<int>{me});
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), me);
    EXPECT_EQ(game->getActivePhase(), 1) << "SkipUntap$ starts the extra turn without its untap step";

    // A plain extra turn still begins with the untap step.
    const int other = (me + 1) % 3;
    ASSERT_EQ(resolve(players[other], put(players[other], "Test Sorcery Alpha", ZoneNames::STACK), ges),
              Response::RespOk);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), other);
    EXPECT_EQ(game->getActivePhase(), 0);
}

TEST_F(ExtraTurnTest, MoraugExtraCombatRunsItsDelayedUntap)
{
    startGame();
    const int me = game->getActivePlayer();
    game->setActivePhase(3); // a main phase
    Server_Card *bear = put(players[me], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[me], put(players[me], "Test Moraug", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraPhaseQueueSize(), 1);
    bear->setTapped(true);
    ASSERT_TRUE(bear->getTapped());

    game->setActivePhase(4); // leaving Main1: the extra combat begins
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_FALSE(bear->getTapped()) << "the delayed trigger untapped creatures as the combat began";
}

TEST_F(ExtraTurnTest, LeavingPlayerDropsTheirExtraTurnsAndSkips)
{
    startGame();
    game->addExtraTurns(2, 2);
    game->addTurnsToSkip(2, 1);
    game->removeParticipant(players[2], Event_Leave::OTHER);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());
    EXPECT_EQ(game->getTurnsToSkip(2), 0);
}

} // namespace
