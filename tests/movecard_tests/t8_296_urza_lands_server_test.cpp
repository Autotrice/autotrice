/** @file t8_296_urza_lands_server_test.cpp
 *  @brief t8-296: the server fill of `Count$UrzaLands.A.B` reads land subtypes (CR 205.3i) from the battlefield
 *         facts, so face-down (CR 708.2) and phased-out (CR 702.26b) permanents are not counted and a permanent
 *         that is now something else (a copy, CR 707.2) is judged by what it is.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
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
    {"mine", "Name:Urza's Mine\nTypes:Land Urza's Mine\n"},
    {"tower", "Name:Urza's Tower\nTypes:Land Urza's Tower\n"},
    {"plant", "Name:Urza's Power Plant\nTypes:Land Urza's Power-Plant\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"sprite", "Name:Test Urza Tap\nTypes:Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ X\nSVar:X:Count$UrzaLands.5.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Urza's Mine", "Urza's Tower", "Urza's Power Plant"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Urza Tap", "main");
    }
    for (int i = 0; i < 36; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8296UrzaLandsServerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card (anywhere) to @p to. A library card is addressed by position, another zone by card id.
    static Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        Server_CardZone *dest = zone(player, to);
        if (from == dest) {
            return card;
        }
        CardToMove move;
        move.set_card_id(from == zone(player, ZoneNames::DECK) ? from->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, 0, 0), Response::RespOk);
        return dest->getCards().last();
    }

    /// The first card called @p name in the hand or library, moved to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Like put(), but the card is marked a commander first (the command zone only takes commanders).
    static Server_Card *putCommander(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    card->setCommander(true);
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no commander " << name.toStdString();
        return nullptr;
    }

    /// Moves every card of @p player's hand back into their library.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            moveTo(player, hand->getCards().first(), ZoneNames::DECK);
        }
    }

    bool urza()
    {
        const rules::BoardView board =
            serverrules::buildBoard({players[0], players[1]}, server.library, players[0], nullptr, false);
        return board.youControlUrzaSet.value_or(false);
    }

    /// Taps @p land for its first mana ability and returns the colorless in @p players[0]'s pool afterwards.
    int tapAndPool(Server_Card *land)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QLatin1String("x")) {
                c->setCount(0);
            }
        }
        Command_TapForMana cmd;
        cmd.set_card_id(land->getId());
        cmd.set_ability_index(0);
        ResponseContainer tapRc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdTapForMana(cmd, tapRc, ges), Response::RespOk);
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QLatin1String("x")) {
                return c->getCount();
            }
        }
        return -1;
    }

    void putSet()
    {
        for (const char *name : {"Urza's Mine", "Urza's Tower", "Urza's Power Plant"}) {
            ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
        }
    }
};

TEST_F(T8296UrzaLandsServerTest, TheFullSetCounts)
{
    startGame();
    EXPECT_FALSE(urza());
    putSet();
    EXPECT_TRUE(urza());
}

TEST_F(T8296UrzaLandsServerTest, AFaceDownLandDoesNotCount)
{
    startGame();
    putSet();
    Server_Card *tower = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Urza's Tower")) {
            tower = card;
        }
    }
    ASSERT_NE(tower, nullptr);
    tower->setFaceDown(true);
    EXPECT_FALSE(urza());
}

TEST_F(T8296UrzaLandsServerTest, APhasedOutLandDoesNotCount)
{
    startGame();
    putSet();
    zone(players[0], ZoneNames::TABLE)->getCards().first()->setPhasedOut(true);
    EXPECT_FALSE(urza());
}

TEST_F(T8296UrzaLandsServerTest, AnOpponentsLandDoesNotCount)
{
    startGame();
    putSet();
    ASSERT_NE(put(players[1], "Urza's Mine", ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(urza());
    zone(players[0], ZoneNames::TABLE)->getCards().first()->setPhasedOut(true);
    EXPECT_FALSE(urza());
}

TEST_F(T8296UrzaLandsServerTest, TappingForManaAddsTheBiggerAmountWithTheFullSet)
{
    startGame();
    EXPECT_EQ(tapAndPool(put(players[0], "Test Urza Tap", ZoneNames::TABLE)), 1);
    putSet();
    EXPECT_EQ(tapAndPool(put(players[0], "Test Urza Tap", ZoneNames::TABLE)), 5);
}

} // namespace
