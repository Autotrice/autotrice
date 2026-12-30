/** @file t8_677_flip_foreach_wins_p2_test.cpp
 *  @brief FlipCoin ForEachPlayer$ Opponent: one flip per opponent, the Win branch runs once with Wins, the Lose
 *         branch once with the losing opponents remembered (Mutalith Vortex Beast).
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

#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Rolls the lowest or the highest value, as set.
class FixedRng : public RNG_Abstract
{
public:
    std::deque<int> results; ///< the next results, 1 heads and 2 tails; empty gives heads
    unsigned int rand(int min, int) override
    {
        if (results.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = results.front();
        results.pop_front();
        return static_cast<unsigned int>(next);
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
    {"fe", "Name:Test Foreach Spell\nManaCost:1 R\nTypes:Sorcery\n"
           "A:SP$ FlipCoin | ForEachPlayer$ Opponent | WinSubAbility$ DBDraw | LoseSubAbility$ DBDmg\n"
           "SVar:DBDraw:DB$ Draw | NumCards$ Wins\n"
           "SVar:DBDmg:DB$ DealDamage | NumDmg$ 3 | Defined$ Remembered\n"},
    {"anyp", "Name:Test Anyp Spell\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ FlipCoin | ForEachPlayer$ Player | WinSubAbility$ DBDraw | LoseSubAbility$ DBDmg\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ Wins\n"
             "SVar:DBDmg:DB$ DealDamage | NumDmg$ 3 | Defined$ Remembered\n"},
    {"plain", "Name:Test Plainfe Spell\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ FlipCoin | ForEachPlayer$ Opponent | WinSubAbility$ DBDraw | LoseSubAbility$ DBDmg\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"
              "SVar:DBDmg:DB$ DealDamage | NumDmg$ 3 | Defined$ Remembered\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Foreach Spell", "main");
    deck.addCard("Test Anyp Spell", "main");
    deck.addCard("Test Plainfe Spell", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FlipForeachWinsTest : public ::testing::Test
{
protected:
    FixedRng testRng;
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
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

namespace
{
int handSize(Server_Player *player)
{
    return player->getZones().value(ZoneNames::HAND)->getCards().size();
}
} // namespace

TEST_F(FlipForeachWinsTest, WinsDrawOnceAndLossesAreDamaged)
{
    startGame();
    const int hand = handSize(players[0]);
    testRng.results = {1, 2}; // opponent B won, opponent C lost
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Foreach Spell", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 37);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(FlipForeachWinsTest, EveryLossIsDamagedAndNothingDrawn)
{
    startGame();
    const int hand = handSize(players[0]);
    testRng.results = {2, 2};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Foreach Spell", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(players[2]->getLifeTotal(), 37);
}

TEST_F(FlipForeachWinsTest, EveryWinDrawsTwoAndDamagesNobody)
{
    startGame();
    const int hand = handSize(players[0]);
    testRng.results = {1, 1};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Foreach Spell", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(FlipForeachWinsTest, UndoRestoresLifeAndHand)
{
    startGame();
    const int hand = handSize(players[0]);
    testRng.results = {1, 2};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Foreach Spell", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(players[2]->getLifeTotal(), 37);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(FlipForeachWinsTest, SupportCheck)
{
    startGame();
    const auto fe = server.library.load(QStringLiteral("fe"));
    ASSERT_TRUE(fe);
    EXPECT_EQ(rules::checkSupport(fe->faces.first()).abilities.value(0).reasons.join(" / ").toStdString(), "");
    // Another player set, or a branch that reads neither count nor memory, stays manual.
    for (const char *name : {"anyp", "plain"}) {
        const auto card = server.library.load(QString::fromLatin1(name));
        ASSERT_TRUE(card) << name;
        EXPECT_FALSE(rules::checkSupport(card->faces.first()).abilities.value(0).reasons.isEmpty()) << name;
    }
}
