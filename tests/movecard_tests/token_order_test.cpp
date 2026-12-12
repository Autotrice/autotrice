/** @file token_order_test.cpp
 *  @brief F2-1: token replacement lines that apply to one creation are tried in every order and the best result is
 *         used (a Food adder with a doubler, a "that many" adder with a doubler, two adders); when no order is best,
 *         the cap is passed or a script is missing the effect stays manual. The doubler's script is read from
 *         FORGE_CARDSFOLDER (skipped when unset).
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"clues2",
     "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 2\n"},
    {"clues49",
     "Name:Test Many Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 49\n"},
    {"soldier", "Name:Test One Soldier\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_soldier | "
                "TokenAmount$ 1\n"},
    {"fang", "Name:Test Fang\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nR:Event$ CreateToken | ActiveZones$ "
             "Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | Type$ AddToken | "
             "TokenScript$ g_1_1_saproling\n"},
    {"took", "Name:Test Took\nManaCost:2 G\nTypes:Creature Halfling\nPT:1/1\nR:Event$ CreateToken | ActiveZones$ "
             "Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | Type$ AddToken | "
             "TokenScript$ c_a_food_sac | Amount$ 1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:3 W\nTypes:Enchantment\nR:Event$ CreateToken | ActiveZones$ Battlefield | "
                "ValidToken$ Card.YouCtrl | ReplaceWith$ Double\nSVar:Double:DB$ ReplaceToken | Type$ Amount\n"},
    {"helm", "Name:Test Helm\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nR:Event$ CreateToken | ActiveZones$ "
             "Battlefield | ValidPlayer$ You | ValidToken$ Artifact | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | "
             "Type$ AddToken | TokenScript$ g_1_1_saproling | Amount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Two Clues", "Test Many Clues", "Test One Soldier", "Test Fang", "Test Took", "Test Helm"}) {
        deck.addCard(name, "main");
    }
    // Two of each real replacer, so one can sit on each side of the table.
    for (const char *name : {"Anointed Procession"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Doubler", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenOrderTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        server.library.addTokenScript("w_1_1_soldier",
                                      "Name:Soldier Token\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\n");
        server.library.addTokenScript("c_a_food_sac", "Name:Food Token\nManaCost:no cost\nTypes:Artifact Food\n"
                                                      "Oracle:{2}, {T}, Sacrifice this artifact: You gain 3 life.\n");
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    /// The real Forge script of a replacer, registered under its own name (false: no FORGE_CARDSFOLDER).
    bool loadReal(const char *file)
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        QFile f(folder + "/" + file);
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
        return true;
    }
};

const char *kRealFiles[] = {"a/anointed_procession.txt"};

#define NEED_REAL_SCRIPTS()                                                                                            \
    do {                                                                                                               \
        for (const char *file : kRealFiles) {                                                                          \
            if (!loadReal(file)) {                                                                                     \
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                           \
            }                                                                                                          \
        }                                                                                                              \
    } while (false)

TEST_F(TokenOrderTest, TookAndADoublerMakeTwoFoods)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Took", ZoneNames::TABLE);
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    // Doubler first: 2 Soldiers, 1 Food. Adder first: 2 Soldiers, 2 Foods. The second is at least as good.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test One Soldier", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "w_1_1_soldier"), 2);
    EXPECT_EQ(tokenCount(players[0], "c_a_food_sac"), 2);
}

TEST_F(TokenOrderTest, ChatterfangAndADoubler)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 4);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 4);
}

TEST_F(TokenOrderTest, TwoAddersUseTheBetterOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    put(players[0], "Test Helm", ZoneNames::TABLE);
    // Helm first: 2 Clues, 2 Saprolings, then Fang adds as many as the 4 tokens: 6. Fang first: 2 + 2 = 4.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 6);
}

TEST_F(TokenOrderTest, UndoRemovesEveryToken)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    put(players[0], "Test Helm", ZoneNames::TABLE);
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const int before = table->getCards().size();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_GT(table->getCards().size(), before);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
    EXPECT_EQ(table->getCards().size(), before);
}

TEST_F(TokenOrderTest, CapCountsTheBestOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    put(players[0], "Test Helm", ZoneNames::TABLE);
    // 49 Clues: Fang first makes 49 + 51 = 100 tokens, Helm first 49 + 53 = 102. The best order is over the cap.
    Server_Card *spell = put(players[0], "Test Many Clues", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], spell), Response::RespContextError);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(TokenOrderTest, FortyDoublersAreRefusedWithoutOverflow)
{
    NEED_REAL_SCRIPTS();
    startGame();
    for (int i = 0; i < 40; ++i) {
        put(players[0], "Test Doubler", ZoneNames::TABLE);
    }
    Server_Card *spell = put(players[0], "Test Two Clues", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], spell), Response::RespContextError); // more than 100 tokens
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

} // namespace
