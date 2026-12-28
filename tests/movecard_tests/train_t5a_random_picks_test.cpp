/** @file train_t5a_random_picks_test.cpp
 *  @brief RANDOM-PICKS: Random/AtRandom on Charm, GenericChoice, ChoosePlayer and ChooseNumber makes the server draw
 *         the answer itself (its RNG) instead of prompting. Made-up scripts.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// Each roll is the next number of the range, so two rolls of one value differ.
class ClimbingRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(min + rolls++ % (max - min + 1));
    }
    int rolls = 0;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"pickplayer", "Name:Test Pick Player\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | Random$ True | SubAbility$ DBGain\n"
                   "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | Defined$ ChosenPlayer\n"},
    {"charm", "Name:Test Random Charm\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Charm | Choices$ ModeA,ModeB | Random$ True\n"
              "SVar:ModeA:DB$ GainLife | LifeAmount$ 1\n"
              "SVar:ModeB:DB$ GainLife | LifeAmount$ 2\n"},
    {"generic", "Name:Test Random Choice\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ GenericChoice | Choices$ ModeA,ModeB | AtRandom$ True | Defined$ You\n"
                "SVar:ModeA:DB$ GainLife | LifeAmount$ 1\n"
                "SVar:ModeB:DB$ GainLife | LifeAmount$ 2\n"},
    {"number", "Name:Test Random Number\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ ChooseNumber | Min$ 2 | Max$ 4 | Random$ True | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ Count$ChosenNumber\n"},
    {"zombie", "Name:Test Random Zombie\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ Token | TokenScript$ b_x_x_zombie | TokenPower$ X | TokenToughness$ X\n"
               "SVar:X:Count$Random.2.6\n"},
    {"sacrandom", "Name:Test Sacrifice Random\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ Sacrifice | SacValid$ Creature | Amount$ 1 | Random$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pick Player", "Test Random Charm", "Test Random Choice", "Test Random Number",
                             "Test Random Zombie", "Test Sacrifice Random"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RandomPicksTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        server.library.addTokenScript("b_x_x_zombie", "Name:Zombie Token\nManaCost:no cost\nColors:black\n"
                                                      "Types:Creature Zombie\nPT:*/*\nOracle:\n");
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(RandomPicksTest, ChoosePlayerPicksTheOpponentWithoutAskingAndUndoRestoresLife)
{
    startGame();
    CAST(spell, "Test Pick Player", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(players[1]->getLifeTotal(), 42);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RandomPicksTest, CharmRunsOneRandomModeWithoutAsking)
{
    startGame();
    CAST(spell, "Test Random Charm", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(players[0]->getLifeTotal(), 41); // LowestRng picks the first mode (+1)
}

TEST_F(RandomPicksTest, GenericChoiceRunsOneRandomBranchWithoutAsking)
{
    startGame();
    CAST(spell, "Test Random Choice", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(RandomPicksTest, SacrificeTakesARandomPermanentWithoutAskingAndUndoRestoresIt)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    const int before = zone(players[0], ZoneNames::TABLE)->getCards().size();
    CAST(spell, "Test Sacrifice Random", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), before - 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), before);
}

TEST_F(RandomPicksTest, ChooseNumberDrawsItsValueWithoutAsking)
{
    startGame();
    CAST(spell, "Test Random Number", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(players[0]->getLifeTotal(), 42); // LowestRng draws Min$ 2
}

TEST_F(RandomPicksTest, ARandomXXTokenRollsXOnce)
{
    startGame();
    ClimbingRng climbing;
    CAST(spell, "Test Random Zombie", players[0]);
    rng = &climbing;
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    rng = &testRng;
    ASSERT_EQ(code, Response::RespOk);
    QStringList pts;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        pts.append(card->getPT());
    }
    EXPECT_EQ(pts, QStringList{QStringLiteral("2/2")});
    EXPECT_EQ(climbing.rolls, 1);
}

} // namespace
