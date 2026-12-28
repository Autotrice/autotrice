/** @file t8_964_tyrant_of_discord_random_sacrifice_repeat_test.cpp
 *  @brief T8-964: a random Sacrifice inside a Repeat (Tyrant of Discord) sacrifices what the server RNG draws.
 *  @ingroup Tests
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"landa", "Name:Test Land A\nTypes:Land\n"},
    {"landb", "Name:Test Land B\nTypes:Land\n"},
    {"tyrant",
     "Name:Test Tyrant of Discord\nManaCost:4 R R R\nTypes:Creature Elemental\nPT:7/7\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigRepeat | "
     "TriggerDescription$ x\n"
     "SVar:TrigRepeat:DB$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBClear | RepeatDefined$ Remembered | "
     "RepeatPresent$ Permanent.nonLand | RepeatCompare$ EQ1 | SubAbility$ DBCleanup\n"
     "SVar:DBClear:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent | Amount$ 1 | RememberSacrificed$ True | "
     "Random$ True\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tyrant of Discord", "Test Land A", "Test Land B"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TyrantRandomSacTest : public ::testing::Test
{
public:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    /// Enters a card from hand onto the battlefield by a move, as a client would, so its enters trigger is offered.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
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

int inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

/// Puts the Tyrant on the stack-less table so its enters trigger runs; returns once the move is done.
void enterTyrant(TyrantRandomSacTest &t, Server_Player *p)
{
    ASSERT_NE(t.enter(p, "Test Tyrant of Discord"), nullptr);
    const QList<Server_Card *> stack = TyrantRandomSacTest::zone(p, ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << "the enters trigger waits on the stack";
    GameEventStorage ges;
    ASSERT_EQ(TyrantRandomSacTest::resolve(p, stack.first(), ges), Response::RespOk);
    // the Repeat's target opponent is asked first: the only opponent is option 0
    Command_PromptResponse answer;
    answer.set_prompt_id(1);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage answerEvents;
    const auto code = p->cmdPromptResponse(answer, rc, answerEvents);
    ASSERT_EQ(code, Response::RespOk);
}

TEST_F(TyrantRandomSacTest, RepeatsAfterANonlandAndStopsAfterALand)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Land A"), nullptr);
    ASSERT_NE(put(players[1], "Test Land B"), nullptr);
    enterTyrant(*this, players[0]);
    // the quiet RNG draws the first candidate: the bear (nonland, repeat), then land A (stop); land B stays
    EXPECT_EQ(inZone(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(inZone(players[1], ZoneNames::GRAVE, "Test Land A"), 1);
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Test Land B"), 1);
}

TEST_F(TyrantRandomSacTest, TheWholeRepeatUndoesAsOneUnit)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Land A"), nullptr);
    ASSERT_NE(put(players[1], "Test Land B"), nullptr);
    enterTyrant(*this, players[0]);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 2);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 3);
}

TEST_F(TyrantRandomSacTest, OnlyLandsSacrificesExactlyOne)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Land A"), nullptr);
    ASSERT_NE(put(players[1], "Test Land B"), nullptr);
    enterTyrant(*this, players[0]);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(TyrantRandomSacTest, NoPermanentsDoesNothing)
{
    startGame();
    enterTyrant(*this, players[0]);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Test Tyrant of Discord"), 1);
}

} // namespace
