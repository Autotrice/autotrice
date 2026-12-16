/** @file changezone_stack_parent_test.cpp
 *  @brief B4: ChangeZone Origin.Stack, Defined Parent, Origin.Command/Exile: B4: ChangeZone Origin.Stack, Defined
 * Parent, Origin.Command/Exile Uses made-up scripts only.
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
    {"echohand", "Name:Test Echo Hand\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Hand\n"},
    {"echoexile", "Name:Test Echo Exile\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                  "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Exile\n"},
    {"echobottom", "Name:Test Echo Bottom\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                   "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                   "LibraryPosition$ -1\n"},
    {"echoshuffle", "Name:Test Echo Shuffle\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                    "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                    "Shuffle$ True\n"},
    {"echodeep", "Name:Test Echo Deep\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                 "LibraryPosition$ 6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Echo Hand", "Test Echo Exile", "Test Echo Bottom", "Test Echo Shuffle", "Test Echo Deep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneStackParentTest : public ::testing::Test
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

static int countNamed(Server_CardZone *z, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : z->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

TEST_F(ChangezoneStackParentTest, SpellReturnsToHandAndUndoPutsItBackOnTheStack)
{
    startGame();
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Hand"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2); // the draw and the spell

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Hand"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChangezoneStackParentTest, SpellGoesToExileAndUndoBringsItBack)
{
    startGame();
    put(players[0], "Test Echo Exile", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Exile", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Exile"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Exile"), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Exile"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Exile"), 0);
}

TEST_F(ChangezoneStackParentTest, SpellGoesToLibraryBottomAndUndoBringsItBack)
{
    startGame();
    put(players[0], "Test Echo Bottom", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Bottom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> deck = zone(players[0], ZoneNames::DECK)->getCards();
    ASSERT_FALSE(deck.isEmpty());
    EXPECT_EQ(deck.last()->getName(), "Test Echo Bottom");
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Bottom"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Bottom"), 0);
}

TEST_F(ChangezoneStackParentTest, SpellShufflesIntoLibraryAndTheShuffleRefusesUndo)
{
    startGame();
    put(players[0], "Test Echo Shuffle", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Shuffle"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Shuffle"), 0);
    // The shuffle loses the old order, so the whole resolve is refused and nothing changes.
    GameEventStorage undoGes;
    EXPECT_NE(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Shuffle"), 1);
}

TEST_F(ChangezoneStackParentTest, LibraryPositionDownTheLibraryStaysManual)
{
    startGame();
    put(players[0], "Test Echo Deep", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Deep", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Deep"), 0);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Deep"), 0);
    // The refused link is left for the table; the spell is not moved by it.
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Deep"), 0);
}

TEST_F(ChangezoneStackParentTest, CommanderSpellReturningToHandStaysManual)
{
    startGame(true);
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setCommander(true);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Hand"), 1);
}

TEST_F(ChangezoneStackParentTest, AutomationOffLeavesTheSpellToTheTable)
{
    startGame(false, false);
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 0);
}

} // namespace
