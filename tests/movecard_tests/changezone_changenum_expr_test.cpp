/** @file changezone_changenum_expr_test.cpp
 *  @brief ChangeZone ChangeNum$ given as a count expression (X or Count$) in a library search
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"search", "Name:Test Search\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ X\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"pick", "Name:Test Pick\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Exile | ChangeType$ Creature | "
             "ChangeNum$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    // P2a: the number of cards to pick is the size of the targeted creature's controller's hand.
    {"banish", "Name:Test Banish\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBHand\n"
               "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ TargetedController | "
               "ChangeType$ Card | ChangeNum$ N | Chooser$ You | StackDescription$ None\n"
               "SVar:N:TargetedController$CardsInHand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Search", "main");
    deck.addCard("Test Pick", "main");
    deck.addCard("Test Banish", "main");
    return deck.writeToString_Native().toStdString();
}

class ChangezoneChangenumExprTest : public ::testing::Test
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

bool onStack(Server_Card *card)
{
    return card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK);
}

static QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

TEST_F(ChangezoneChangenumExprTest, LibrarySearchWithCountOfZeroTakesNothingAndResolves)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Search", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // nothing to choose
    EXPECT_FALSE(onStack(spell));                  // it resolved (X = 0 creatures)
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    ASSERT_NE(libraryIds(players[0]), before) << "the search still shuffled";
    // The shuffle is taken back: the library gets its old order again.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(libraryIds(players[0]), before) << "the order the shuffle replaced is back";
}

TEST_F(ChangezoneChangenumExprTest, LibrarySearchWithPositiveCountAsksForThatMany)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Search", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // one creature on the table: pick up to one
}

TEST_F(ChangezoneChangenumExprTest, HandPickWithCountOfZeroMovesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(onStack(spell));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

// The amount reads the controller of the card an earlier link targeted, not the caster.
TEST_F(ChangezoneChangenumExprTest, TargetedControllersHandSizeSetsHowManyToPick)
{
    for (const bool emptyHand : {false, true}) {
        SCOPED_TRACE(emptyHand ? "empty hand" : "two cards");
        startGame();
        Server_Player *victim = players[1];
        Server_Card *bear = put(victim, "Test Bear");
        ASSERT_NE(bear, nullptr);
        if (!emptyHand) {
            put(victim, "Test Bear", ZoneNames::HAND);
            put(victim, "Test Bear", ZoneNames::HAND);
        }
        const int hand = zone(victim, ZoneNames::HAND)->getCards().size();
        Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(victim->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_EQ(zone(victim, ZoneNames::HAND)->getCards().size(), hand) << "nothing moves until picked";
        if (emptyHand) {
            EXPECT_EQ(game->getPendingResolve(), nullptr); // X = 0: nothing to pick
            EXPECT_FALSE(onStack(spell));
        } else {
            EXPECT_GT(hand, 0);
            EXPECT_NE(game->getPendingResolve(), nullptr); // the caster picks up to that many from the victim's hand
        }
        delete game;
        game = nullptr;
    }
}

} // namespace
