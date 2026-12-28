/** @file setlife_redistribute_test.cpp
 *  @brief SetLife Redistribute$ with PlayerChoices$ and ChoiceAmount$ Any: SetLife Redistribute$ with PlayerChoices$
 * and ChoiceAmount$ Any Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"swap", "Name:Test Swap\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | PlayerChoices$ Player | ChoiceAmount$ Any | "
             "ChoicePrompt$ Choose any number of players | Redistribute$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Swap", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SetlifeRedistributeTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

Response::ResponseCode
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

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

void setLife(Server_Player *p, int total)
{
    GameEventStorage ges;
    mutators::changeLife(p, ges, total - p->getLifeTotal());
}

TEST_F(SetlifeRedistributeTest, CasterPicksPlayersAndDealsTotalsBackAndUndoRestores)
{
    startGame();
    setLife(players[0], 10);
    setLife(players[1], 30);
    setLife(players[2], 20);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Swap", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_TRUE(pick.has_prompt());
    EXPECT_EQ(pick.prompt().options_size(), 3);
    EXPECT_NE(QString::fromStdString(pick.prompt().text()).indexOf("Choose any number of players"), -1);
    // Pick A and B (options 0, 1): A then asks whose total it takes.
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    const Event_PromptRequest give = requestOf(second);
    ASSERT_TRUE(give.has_prompt());
    ASSERT_EQ(give.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], give.prompt().prompt_id(), {1}, done), Response::RespOk); // A takes B's 30
    EXPECT_EQ(players[0]->getLifeTotal(), 30);
    EXPECT_EQ(players[1]->getLifeTotal(), 10); // the last one gets the total left
    EXPECT_EQ(players[2]->getLifeTotal(), 20); // not chosen
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 10);
    EXPECT_EQ(players[1]->getLifeTotal(), 30);
    EXPECT_EQ(players[2]->getLifeTotal(), 20);
}

TEST_F(SetlifeRedistributeTest, ChoosingNobodyChangesNothing)
{
    startGame();
    setLife(players[1], 25);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Swap", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_TRUE(pick.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 25);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(SetlifeRedistributeTest, AutomationOffRefusesAndChangesNothing)
{
    startGame(false, false);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], put(players[0], "Test Swap", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
