/** @file library_top_defined_test.cpp
 *  @brief ZO1: library cards named by Defined$ TopOfLibrary (23 cards): ZO1: library cards named by Defined$
 * TopOfLibrary (23 cards) Uses made-up scripts only.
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
    {"take", "Name:Test Take\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand\n"},
    {"mill", "Name:Test Mill Maybe\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Graveyard | Optional$ True\n"},
    {"bottom",
     "Name:Test Bottom\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Library | LibraryPosition$ -1\n"},
    {"exile", "Name:Test Exile\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile\n"},
    {"hide", "Name:Test Hide\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | ExileFaceDown$ True\n"},
    {"ante", "Name:Test Ante\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Ante\n"},
    {"gateno", "Name:Test Gate Blocked\nManaCost:1\nTypes:Sorcery\n"
               "A:SP$ Mill | Defined$ You | NumCards$ 1 | RememberMilled$ True | SubAbility$ DBMove\n"
               "SVar:DBMove:DB$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
               "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ EQ0\n"},
    {"gateyes", "Name:Test Gate Open\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ Mill | Defined$ You | NumCards$ 1 | RememberMilled$ True | SubAbility$ DBMove\n"
                "SVar:DBMove:DB$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
                "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ EQ1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Take", "Test Mill Maybe", "Test Bottom", "Test Exile", "Test Hide", "Test Ante",
                             "Test Gate Blocked", "Test Gate Open"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class LibraryTopDefinedTest : public ::testing::Test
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

QString noticeText(const GameEventStorage &ges)
{
    QString out;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            const auto &n = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
            out += QString::fromStdString(n.reason()) + QLatin1Char(';');
        }
    }
    return out;
}

unsigned pendingId(const Server_Game *game)
{
    return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
}

Response::ResponseCode answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    cmd.add_option(option);
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

TEST_F(LibraryTopDefinedTest, TopCardGoesToTheHandAndUndoPutsItBackOnTop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Take", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    const int size = deck->getCards().size();
    const int handSize = hand->getCards().size();
    const int topId = deck->getCards().first()->getId();
    const QString topName = deck->getCards().first()->getName();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size - 1);
    ASSERT_EQ(hand->getCards().size(), handSize + 1);
    EXPECT_EQ(hand->getCards().last()->getName(), topName);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size);
    EXPECT_EQ(deck->getCards().first()->getId(), topId);
    EXPECT_EQ(hand->getCards().size(), handSize);
}

TEST_F(LibraryTopDefinedTest, OptionalGraveyardMoveAsksAndNoMovesNothing)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Mill Maybe", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int size = deck->getCards().size();
    const int graveSize = grave->getCards().size();
    const int topId = deck->getCards().first()->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    GameEventStorage declined;
    ASSERT_EQ(answer(players[0], pendingId(game), 1, declined), Response::RespOk); // "No"
    EXPECT_EQ(deck->getCards().size(), size);
    EXPECT_EQ(grave->getCards().size(), graveSize + 1); // only the resolved spell

    Server_Card *second = put(players[0], "Test Mill Maybe", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    const int size2 = deck->getCards().size();
    const int graveSize2 = grave->getCards().size();
    const int topId2 = deck->getCards().first()->getId();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk);
    ASSERT_NE(pendingId(game), 0u);
    GameEventStorage accepted;
    ASSERT_EQ(answer(players[0], pendingId(game), 0, accepted), Response::RespOk); // "Yes"
    EXPECT_EQ(deck->getCards().size(), size2 - 1);
    EXPECT_EQ(grave->getCards().size(), graveSize2 + 2); // the milled card and the spell
    (void)topId;
    (void)topId2;

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size2);
    EXPECT_EQ(deck->getCards().first()->getId(), topId2);
}

TEST_F(LibraryTopDefinedTest, TopCardToTheBottomAndUndoRestoresItsPosition)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Bottom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int size = deck->getCards().size();
    Server_Card *top = deck->getCards().first();
    const int topId = top->getId();
    const QString name = top->getName();
    const int secondId = deck->getCards().at(1)->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(deck->getCards().size(), size);
    EXPECT_EQ(deck->getCards().first()->getId(), secondId);
    EXPECT_EQ(deck->getCards().last()->getName(), name);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size);
    EXPECT_EQ(deck->getCards().first()->getId(), topId);
}

TEST_F(LibraryTopDefinedTest, TopCardExiledFaceUpAndFaceDown)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    Server_Card *up = put(players[0], "Test Exile", ZoneNames::STACK);
    ASSERT_NE(up, nullptr);
    const int size = deck->getCards().size();
    const QString upName = deck->getCards().first()->getName();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], up, ges), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size - 1);
    ASSERT_GE(exile->getCards().size(), 1);
    EXPECT_EQ(exile->getCards().first()->getName(), upName);
    EXPECT_FALSE(exile->getCards().first()->getFaceDown());

    Server_Card *down = put(players[0], "Test Hide", ZoneNames::STACK);
    ASSERT_NE(down, nullptr);
    const int size2 = deck->getCards().size();
    const int exiled = exile->getCards().size();
    const int topId = deck->getCards().first()->getId();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], down, ges2), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size2 - 1);
    ASSERT_EQ(exile->getCards().size(), exiled + 1);
    EXPECT_TRUE(exile->getCards().first()->getFaceDown());

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size2);
    EXPECT_EQ(exile->getCards().size(), exiled);
    EXPECT_EQ(deck->getCards().first()->getId(), topId); // the old id is given back
}

TEST_F(LibraryTopDefinedTest, AnteStaysManualAndChangesNothing)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Ante", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int size = deck->getCards().size();
    const int topId = deck->getCards().first()->getId();
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(deck->getCards().size(), size);
    EXPECT_EQ(deck->getCards().first()->getId(), topId);
}

TEST_F(LibraryTopDefinedTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Take", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int size = deck->getCards().size();
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(deck->getCards().size(), size);
}

TEST_F(LibraryTopDefinedTest, EmptyLibraryMovesNothing)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Take", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    while (!deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
    }
    const int handSize = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handSize);
}

TEST_F(LibraryTopDefinedTest, RememberedGateDecidesWhetherTheTopCardMoves)
{
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    Server_Card *blocked = put(players[0], "Test Gate Blocked", ZoneNames::STACK);
    ASSERT_NE(blocked, nullptr);
    int size = deck->getCards().size();
    int handSize = hand->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], blocked, ges), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size - 1); // milled one card; EQ0 fails, so nothing is taken
    EXPECT_EQ(hand->getCards().size(), handSize);

    Server_Card *open = put(players[0], "Test Gate Open", ZoneNames::STACK);
    ASSERT_NE(open, nullptr);
    size = deck->getCards().size();
    handSize = hand->getCards().size();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], open, ges2), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), size - 2); // milled one, and EQ1 holds: the next top goes to the hand
    EXPECT_EQ(hand->getCards().size(), handSize + 1);
}

} // namespace
