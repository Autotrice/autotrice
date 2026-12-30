/** @file t8_698_loop_replan_test.cpp
 *  @brief A repeated pass that asks a question is planned one pass at a time, on the live board.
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

#include <QFile>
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
#include <libcockatrice/rules/card_script.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"landa", "Name:Test Land A\nTypes:Land\n"},
    {"landb", "Name:Test Land B\nTypes:Land\n"},
    {"rain", "Name:Test Rain\nManaCost:G\nTypes:Sorcery\n"},
    // Primal Surge's shape: exile the top card; you may put a permanent onto the battlefield, and if you do, repeat.
    {"surge",
     "Name:Test Surge\nManaCost:G\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatDefined$ "
     "Remembered | RepeatPresent$ Permanent | RepeatCompare$ EQ1\nSVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | "
     "ChangeValid$ Card | DestinationZone$ Exile | ForgetOtherRemembered$ True | RememberChanged$ True | "
     "SubAbility$ DBChangeZone\nSVar:DBChangeZone:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
     "Defined$ Remembered | ConditionDefined$ Remembered | ConditionPresent$ Permanent | ConditionCompare$ EQ1 | "
     "Optional$ True | RememberChanged$ True | ForgetOtherRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Surge", "Test Rain", "Test Land A", "Test Land B"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LoopReplanTest : public ::testing::Test
{
public:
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

    /// Answers the open yes/no question: 0 is yes, 1 is no.
    Response::ResponseCode answer(Server_Player *player, unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve()->promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

/// Puts the named cards on top of @p player's library, the first name on top.
void stackLibrary(Server_Player *player, std::initializer_list<const char *> names)
{
    QList<QString> reversed;
    for (const char *name : names) {
        reversed.prepend(QString::fromLatin1(name));
    }
    for (const QString &name : reversed) {
        Server_Card *card = LoopReplanTest::put(player, name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, LoopReplanTest::zone(player, ZoneNames::HAND), {&move},
                                   LoopReplanTest::zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
}

int inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

TEST(LoopReplanSupport, PrimalSurgeIsSupported)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QFile file(folder + QStringLiteral("/p/primal_surge.txt"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed);
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST_F(LoopReplanTest, EachPassAsksAfterItsCardIsExiledAndARefusedMayEndsTheLoop)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Land A", "Test Land B"});
    Server_Card *spell = put(p, "Test Surge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Bear"), 1) << "the card is seen before the may";
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(answer(p, 0), Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the second pass asks about its own card";
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Land A"), 1);
    ASSERT_EQ(answer(p, 1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Land A"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, "Test Land A"), 0);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Land B"), 0) << "no third pass";
}

/// t8-988 pin: Primal Surge's marker keeps its planned stop across resumed segments. Three permanents taken, then a
/// non-permanent ends the loop without a question.
TEST_F(LoopReplanTest, ThreeTakenPassesThenANonPermanentEnds)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Land A", "Test Land B", "Test Rain"});
    Server_Card *spell = put(p, "Test Surge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    for (const char *name : {"Test Bear", "Test Land A", "Test Land B"}) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << name;
        EXPECT_EQ(inZone(p, ZoneNames::EXILE, name), 1) << name;
        ASSERT_EQ(answer(p, 0), Response::RespOk);
        EXPECT_EQ(inZone(p, ZoneNames::TABLE, name), 1) << name;
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Rain"), 1);
}

TEST_F(LoopReplanTest, ANonPermanentEndsTheLoopWithoutAQuestion)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Rain", "Test Bear"});
    Server_Card *spell = put(p, "Test Surge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, "Test Land A"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Rain"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(LoopReplanTest, TheWholeLoopUndoesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Bear", "Test Rain"});
    Server_Card *spell = put(p, "Test Surge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int library = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, "Test Bear"), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().first()->getName(), "Test Land A");
}

} // namespace
