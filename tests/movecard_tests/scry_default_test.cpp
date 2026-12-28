/** @file scry_default_test.cpp
 *  @brief Tests for a Scry without ScryNum$, which is scry 1: the support check, the prompt, undo, and the shapes
 *         that stay manual. Scripts are made-up cards.
 *         Grouped test: the shared `RNG_Abstract *rng = nullptr;` comes from the group.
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    {"plain", "Name:Test Plain Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry\n"},
    {"chain", "Name:Test Chained Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | SpellDescription$ Scry 1.\n"},
    {"unreadable",
     "Name:Test Unreadable Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ X\nSVar:X:Count$Intensity\n"},
    {"opponents",
     "Name:Test Opponents Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | Defined$ Opponent | Optional$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Plain Scry", "Test Chained Scry", "Test Unreadable Scry", "Test Opponents Scry"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == false) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ScryDefaultTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
                          .commanderRules = false,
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(ScryDefaultTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Scry | SpellDescription$ Scry 1.")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Scry | Optional$ True")), QStringList{});
    // Only a missing value has the default; one the server can't read keeps its reason.
    const QStringList unreadable{QStringLiteral("expr:Scry.ScryNum")};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ X")), unreadable);
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 0")), unreadable);
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 21")),
              QStringList{QStringLiteral("cap:Scry.ScryNum")});
    // #2231 gave Surveil the same default (surveil 1); Dig still has none.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Surveil")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | ChangeNum$ 1")),
              QStringList{QStringLiteral("expr:Dig.DigNum")});
    // M374: each opponent is asked their own "may"; a player the server can't ask one by one stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Scry | Defined$ Opponent | Optional$ True")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Scry | Defined$ TriggeredPlayer | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
}

TEST_F(ScryDefaultTest, LooksAtOneCardAndUndoes)
{
    startGame();
    Server_Card *card = cast(players[0], "Test Plain Scry");
    ASSERT_NE(card, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], card, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 1);
    EXPECT_EQ(request.prompt().min(), 0u);
    EXPECT_EQ(request.prompt().max(), 1u);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), before.mid(1) + before.mid(0, 1));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(ScryDefaultTest, KeepingTheCardLeavesTheLibraryAlone)
{
    startGame();
    Server_Card *card = cast(players[0], "Test Chained Scry");
    ASSERT_NE(card, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], card, asked), Response::RespOk);
    ASSERT_EQ(requestOf(asked).prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(ScryDefaultTest, ManualShapesAskNothing)
{
    startGame();
    for (const char *name : {"Test Unreadable Scry"}) {
        Server_Card *card = cast(players[0], name);
        ASSERT_NE(card, nullptr);
        const QList<int> before = library(players[0]);
        GameEventStorage ges;
        resolve(players[0], card, ges);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << name;
        EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << name;
        EXPECT_EQ(library(players[0]), before) << name;
    }
}

// M374: "each opponent may scry 1" asks each opponent their own question; a "no" scries nothing for them.
TEST_F(ScryDefaultTest, EachOpponentIsAskedTheirOwnMay)
{
    startGame();
    Server_Card *card = cast(players[0], "Test Opponents Scry");
    ASSERT_NE(card, nullptr);
    const QList<int> casterBefore = library(players[0]);
    const QList<int> declinedBefore = library(players[1]);
    const QList<int> acceptedBefore = library(players[2]);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], card, asked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage no;
    ASSERT_EQ(answer(players[1], pendingId(), {1}, no), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    GameEventStorage yes;
    ASSERT_EQ(answer(players[2], pendingId(), {0}, yes), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage bottom;
    ASSERT_EQ(answer(players[2], pendingId(), {0}, bottom), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(library(players[0]), casterBefore);
    EXPECT_EQ(library(players[1]), declinedBefore);
    EXPECT_EQ(library(players[2]), acceptedBefore.mid(1) + acceptedBefore.mid(0, 1));
}

} // namespace
