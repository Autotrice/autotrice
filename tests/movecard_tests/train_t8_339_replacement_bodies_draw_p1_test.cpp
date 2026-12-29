/**
 * @file train_t8_339_replacement_bodies_draw_p1_test.cpp
 * @brief t8-339 (part 1): the optional draw skip (Obstinate Familiar). The draw gate asks the controller before
 *        skipping; "no" draws normally. Uses made-up scripts only.
 * @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const auto &req = event.GetExtension(Event_PromptRequest::ext);
                if (req.prompt().options_size() > 0) {
                    prompts.append(req);
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }

    QList<Event_PromptRequest> prompts;
};

class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Obstinate Familiar, verbatim: the two AI keys are hints and change no rule.
    {"familiar", "Name:Test Familiar\nManaCost:R\nTypes:Creature Lizard\nPT:1/1\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | Prevent$ True | "
                 "AICheckSVar$ AIHandling | AISVarCompare$ EQ0\n"
                 "SVar:AIHandling:Count$ValidLibrary Card.YouOwn\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"divination", "Name:Test Divination\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Familiar", "Test Cantrip", "Test Divination"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OptionalDrawSkipTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 3; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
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
        game->setActivePhase(3);
        for (auto *ui : uis) {
            ui->prompts.clear();
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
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

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        const auto code = player->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        const auto code = player->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Event_PromptRequest lastPrompt(const GameEventStorage &ges) const
    {
        Event_PromptRequest found = uis[0]->prompts.isEmpty() ? Event_PromptRequest() : uis[0]->prompts.last();
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                const auto &candidate = item->getGameEvent().GetExtension(Event_PromptRequest::ext);
                if (candidate.prompt().options_size() > 0) {
                    found = candidate;
                }
            }
        }
        return found;
    }

    Response::ResponseCode answer(const Event_PromptRequest &prompt, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt().prompt_id());
        cmd.add_option(option);
        const auto code = players[0]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }
};

TEST_F(OptionalDrawSkipTest, AsksAndSkipsTheDrawWhenAccepted)
{
    startGame();
    put(players[0], "Test Familiar");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest may = lastPrompt(ges);
    ASSERT_TRUE(may.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(may, 0, done), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(OptionalDrawSkipTest, DeclinedDrawsNormallyAndUndoes)
{
    startGame();
    put(players[0], "Test Familiar");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest may = lastPrompt(ges);
    ASSERT_TRUE(may.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(may, 1, done), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

} // namespace
