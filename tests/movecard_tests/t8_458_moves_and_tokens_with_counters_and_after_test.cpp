/** @file t8_458_moves_and_tokens_with_counters_and_after_test.cpp
 *  @brief t8-458: a Token link's `WithCountersType$` / `WithCountersAmount$`: the tokens enter with those counters (a
 *         0/0 token with +1/+1 counters survives), the amount may be computed, and undo takes the counters back with
 *         the tokens. Uses made-up scripts only.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// Made-up scripts. The Ooze token is 0/0, so it only stays on the battlefield if the counters are put on as it is made.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ooze", "Name:Test Ooze\nManaCost:2 G\nTypes:Sorcery\n"
             "A:SP$ Token | TokenScript$ g_0_0_ooze | WithCountersType$ P1P1 | WithCountersAmount$ 2\n"},
    {"oozeone", "Name:Test Ooze One\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Token | TokenScript$ g_0_0_ooze | WithCountersType$ P1P1\n"},
    {"oozecomputed", "Name:Test Ooze Computed\nManaCost:1 G\nTypes:Sorcery\n"
                     "A:SP$ Token | TokenScript$ g_0_0_ooze | WithCountersType$ P1P1 | WithCountersAmount$ X\n"
                     "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"oozenoamount", "Name:Test Ooze No Type\nManaCost:G\nTypes:Sorcery\n"
                     "A:SP$ Token | TokenScript$ g_0_0_ooze | WithCountersAmount$ 2\n"},
    {"oozenocounters", "Name:Test Ooze Plain\nManaCost:G\nTypes:Sorcery\n"
                       "A:SP$ Token | TokenScript$ g_0_0_ooze\n"},
    {"oozenoread", "Name:Test Ooze Unreadable\nManaCost:G\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenScript$ g_0_0_ooze | WithCountersType$ P1P1 | WithCountersAmount$ 0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 5 == 0   ? "Test Ooze"
                     : i % 5 == 1 ? "Test Ooze One"
                     : i % 5 == 2 ? "Test Ooze Computed"
                     : i % 5 == 3 ? "Test Ooze Plain"
                                  : "Test Bear",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MovesAndTokensWithCountersTest : public ::testing::Test
{
protected:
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
        server.library.addTokenScript("g_0_0_ooze",
                                      "Name:Test Ooze Token\nColors:green\nTypes:Creature Ooze\nPT:0/0\n");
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

    void startGame(bool automate = true)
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

    static QList<Server_Card *> tokens(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Ooze Token")) {
                out.append(card);
            }
        }
        return out;
    }

    static int countersOf(Server_Card *card, const QString &type)
    {
        const int id = card->counterIdForType(type);
        return id < 0 ? 0 : card->getCounters().value(id, 0);
    }
};

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

} // namespace

TEST_F(MovesAndTokensWithCountersTest, ParserAcceptsTokenCounters)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Ooze").isEmpty())
        << reasonsOf(server.library, "Test Ooze").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Test Ooze One").isEmpty())
        << reasonsOf(server.library, "Test Ooze One").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Test Ooze Computed").isEmpty())
        << reasonsOf(server.library, "Test Ooze Computed").join(' ').toStdString();
}

TEST_F(MovesAndTokensWithCountersTest, ParserRefusesAnAmountWithoutATypeOrOneItCannotRead)
{
    EXPECT_TRUE(
        reasonsOf(server.library, "Test Ooze No Type").contains(QStringLiteral("token-param:Token.WithCountersAmount")))
        << reasonsOf(server.library, "Test Ooze No Type").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Test Ooze Unreadable")
                    .contains(QStringLiteral("token-param:Token.WithCountersAmount")))
        << reasonsOf(server.library, "Test Ooze Unreadable").join(' ').toStdString();
}

// The 0/0 Ooze enters with two +1/+1 counters: they are put on in the step that makes it, so it is never 0/0 on the
// battlefield, and undo takes them back with it.
TEST_F(MovesAndTokensWithCountersTest, TokenEntersWithItsCountersAndUndoesAsOneUnit)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Ooze", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> made = tokens(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(countersOf(made.first(), QStringLiteral("P1P1")), 2);
    EXPECT_EQ(made.first()->getPT(), QStringLiteral("2/2"));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(tokens(players[0]).isEmpty());
}

TEST_F(MovesAndTokensWithCountersTest, TypeAloneMeansOneCounter)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Ooze One", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> made = tokens(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(countersOf(made.first(), QStringLiteral("P1P1")), 1);
}

TEST_F(MovesAndTokensWithCountersTest, ComputedCounterAmountIsReadWhenTheTokensAreMade)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Ooze Computed", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> made = tokens(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(countersOf(made.first(), QStringLiteral("P1P1")), 2);
}

TEST_F(MovesAndTokensWithCountersTest, AutomationOffRefusesTheToken)
{
    startGame(false);
    Server_Card *spell = put(players[0], "Test Ooze", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(tokens(players[0]).isEmpty());
}
