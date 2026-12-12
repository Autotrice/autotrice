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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"Temporal Manipulation", "Name:Temporal Manipulation\nManaCost:3 U U\nTypes:Sorcery\nA:SP$ AddTurn | NumTurns$ 1 "
                              "| SpellDescription$ Take an "
                              "extra turn after this one.\n"},
    {"Test Skip", "Name:Test Skip\nManaCost:1\nTypes:Sorcery\nA:SP$ SkipTurn | Defined$ You | NumTurns$ 1\n"},
    {"Test Delayed", "Name:Test Delayed\nManaCost:1\nTypes:Sorcery\nA:SP$ AddTurn | NumTurns$ 1 | "
                     "ExtraTurnDelayedTrigger$ DBDelTrig\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Temporal Manipulation", "Test Skip", "Test Delayed"}) {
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
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SkipTurn | NumTurns$ 2 | Defined$ You")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | NumTurns$ 1 | SkipUntap$ True")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ AddTurn | NumTurns$ Z")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig"))
            .isEmpty());
    for (const char *api : {"AddTurn", "SkipTurn"}) {
        EXPECT_NE(EffectHandlerRegistry::instance().find(QString::fromLatin1(api)), nullptr) << api;
    }
}

TEST_F(ExtraTurnTest, ExtraTurnComesNextThenSeatOrderResumes)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, put(caster, "Temporal Manipulation", ZoneNames::STACK), ges), Response::RespOk);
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
    ASSERT_EQ(resolve(caster, put(caster, "Temporal Manipulation", ZoneNames::STACK), ges), Response::RespOk);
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
    ASSERT_EQ(resolve(players[first], put(players[first], "Temporal Manipulation", ZoneNames::STACK), ges),
              Response::RespOk);
    ASSERT_EQ(resolve(players[other], put(players[other], "Temporal Manipulation", ZoneNames::STACK), ges),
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
    ASSERT_EQ(resolve(caster, put(caster, "Temporal Manipulation", ZoneNames::STACK), ges), Response::RespOk);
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
