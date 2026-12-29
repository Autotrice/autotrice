/** @file make_card_seek_test.cpp
 *  @brief MakeCard and Seek remaining shapes: MakeCard and Seek remaining shapes
 *         Uses made-up scripts only.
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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"seektypes", "Name:Test Seek Types\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Types$ Card.Land,Card.nonLand\n"},
    {"seektypesnum",
     "Name:Test Seek Types Num\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Num$ 2 | Types$ Land,Creature\n"},
    {"seekx", "Name:Test Seek X\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Num$ X | Type$ Land\nSVar:X:Count$Valid "
              "Land.YouCtrl\n"},
    {"mklib", "Name:Test Make Library\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Bear | "
              "Zone$ Library | Amount$ 3\n"},
    {"mklibtop",
     "Name:Test Make Library Top\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Bear | "
     "Zone$ Library | Amount$ 2 | LibraryPosition$ 0\n"},
    {"mkchosen",
     "Name:Test Make Chosen\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ ChosenName | "
     "Zone$ Library\n"},
};

const char *kSpells[] = {"Test Seek Types",   "Test Seek Types Num",   "Test Seek X",
                         "Test Make Library", "Test Make Library Top", "Test Make Chosen"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kSpells) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MakeCardSeekTest : public ::testing::Test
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

/// Moves the first card called @p name from the library to the stack.
static Server_Card *cast(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
            return stack->getCards().last();
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
    return nullptr;
}

/// Puts a card called names[i] at library index i, for each i in turn.
static void arrange(Server_Player *player, const QStringList &names)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    for (int i = 0; i < names.size(); ++i) {
        const QList<Server_Card *> cards = deck->getCards();
        int from = -1;
        for (int j = i; j < cards.size(); ++j) {
            if (cards[j]->getName() == names[i]) {
                from = j;
                break;
            }
        }
        ASSERT_GE(from, 0) << names[i].toStdString();
        if (from == i) {
            continue;
        }
        CardToMove move;
        move.set_card_id(from);
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
    }
}

static QList<int> libraryIds(Server_Player *player)
{
    QList<int> result;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        result.append(card->getId());
    }
    return result;
}

TEST_F(MakeCardSeekTest, SeekTypesTakesOneCardPerSelectorAndUndoRestoresTheLibrary)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Types");
    arrange(p, {"Test Bear", "Test Bear", "Test Forest", "Test Bear"});
    const QList<int> before = libraryIds(p);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), handBefore + 2);
    EXPECT_NE(hand->getCard(before[2]), nullptr); // the land
    EXPECT_NE(hand->getCard(before[0]), nullptr); // the first nonland
    EXPECT_EQ(int(libraryIds(p).size()), int(before.size()) - 2);
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
}

TEST_F(MakeCardSeekTest, SeekTypesNumTakesNumCardsForEachSelector)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Types Num");
    arrange(p, {"Test Forest", "Test Bear", "Test Forest", "Test Bear", "Test Forest"});
    const QList<int> before = libraryIds(p);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    for (int i : {0, 1, 2, 3}) {
        EXPECT_NE(hand->getCard(before[i]), nullptr) << i; // two lands, then two creatures
    }
    EXPECT_EQ(hand->getCard(before[4]), nullptr);
    EXPECT_EQ(int(libraryIds(p).size()), int(before.size()) - 4);
}

TEST_F(MakeCardSeekTest, SeekNumFromACount)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek X");
    put(p, "Test Forest"); // X = 1 land the caster controls
    const int libBefore = int(libraryIds(p).size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(int(libraryIds(p).size()), libBefore - 1);
}

TEST_F(MakeCardSeekTest, MakeCardIntoTheLibraryShufflesItInAndUndoDeletesIt)
{
    class HighestRng : public RNG_Abstract
    {
    public:
        unsigned int rand(int, int max) override
        {
            return static_cast<unsigned int>(max);
        }
    } highest;
    startGame();
    rng = &highest;
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Library");
    const QList<int> before = libraryIds(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QList<int> after = libraryIds(p);
    ASSERT_EQ(int(after.size()), int(before.size()) + 3);
    EXPECT_EQ(after.mid(0, int(before.size())), before); // the rng put them all under the old cards
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    for (int i = int(before.size()); i < int(after.size()); ++i) {
        EXPECT_EQ(deck->getCards().at(i)->getName(), QString("Test Bear"));
        EXPECT_FALSE(deck->getCards().at(i)->getFaceDown());
        EXPECT_FALSE(deck->getCards().at(i)->getDestroyOnZoneChange()); // a real card, not a token
    }
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before);
    rng = &testRng;
}

TEST_F(MakeCardSeekTest, MakeCardIntoTheLibraryAtPositionZeroGoesOnTop)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Library Top");
    const QList<int> before = libraryIds(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QList<int> after = libraryIds(p);
    ASSERT_EQ(int(after.size()), int(before.size()) + 2);
    EXPECT_EQ(after.mid(2), before);
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before);
}

TEST_F(MakeCardSeekTest, ChosenNameStaysManualAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Chosen");
    const QList<int> before = libraryIds(p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(libraryIds(p), before);
}

TEST_F(MakeCardSeekTest, AutomationOffMakesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Library Top");
    const QList<int> before = libraryIds(p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(libraryIds(p), before);
}

} // namespace
