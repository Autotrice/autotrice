/** @file t8_599_loop_amounts_and_remembered_objects_in_loops_test.cpp
 *  @brief T8-599: a RepeatEach pass whose ChangeZone ChangeNum$ counts exactly the cards that same link picks from
 *         is planned with no cap (ChangeNum$ All), so each player takes any number of matching cards from their own
 *         hand or graveyard. One undo takes the whole loop back. Uses made-up scripts only.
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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    // The hand shape of Tempting Wurm / Worlds Within Worlds: X counts exactly the link's own candidates.
    {"eachhand", "Name:Test Each Hand\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Put\n"
                 "SVar:Put:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature.Elf | "
                 "DefinedPlayer$ Player.IsRemembered | ChangeNum$ X | Mandatory$ True\n"
                 "SVar:X:Count$ValidHand Creature.Elf.RememberedPlayerCtrl\n"},
    // The graveyard shape of Grave Sifter, without the chosen type.
    {"eachgrave", "Name:Test Each Grave\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ PutG\n"
                  "SVar:PutG:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.Elf | "
                  "DefinedPlayer$ Remembered | Chooser$ Remembered | ChangeNum$ X | Mandatory$ True\n"
                  "SVar:X:Count$ValidGraveyard Creature.Elf.RememberedPlayerCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Each Hand", "Test Each Grave"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Elf", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LoopAmountsTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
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

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }
};

TEST_F(LoopAmountsTest, EachPlayerPutsAnyNumberOfMatchingCardsFromTheirHandAndUndoesAsOne)
{
    startGame();
    for (Server_Player *p : players) {
        put(p, "Test Elf", ZoneNames::HAND);
        put(p, "Test Elf", ZoneNames::HAND);
        put(p, "Test Bear", ZoneNames::HAND);
        ASSERT_EQ(count(p, ZoneNames::HAND, "Test Elf"), 2);
    }
    const QList<int> bears{count(players[0], ZoneNames::HAND, "Test Bear"),
                           count(players[1], ZoneNames::HAND, "Test Bear"),
                           count(players[2], ZoneNames::HAND, "Test Bear")};
    Server_Card *spell = put(players[0], "Test Each Hand", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Elf"), 2) << "no cap: both elves of player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Elf"), 0);
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Bear"), bears[i]) << "a non-matching card is not taken";
    }

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE, "Test Elf"), 0);
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Elf"), 2);
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Bear"), bears[i]);
    }
}

TEST_F(LoopAmountsTest, EachPlayerTakesAnyNumberOfMatchingCardsFromTheirGraveyardAndUndoesAsOne)
{
    startGame();
    for (Server_Player *p : players) {
        put(p, "Test Elf", ZoneNames::GRAVE);
        put(p, "Test Elf", ZoneNames::GRAVE);
        put(p, "Test Bear", ZoneNames::GRAVE);
        ASSERT_EQ(count(p, ZoneNames::GRAVE, "Test Elf"), 2);
    }
    Server_Card *spell = put(players[0], "Test Each Grave", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::GRAVE, "Test Elf"), 0) << "no cap: both elves of player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Elf"), 2);
        EXPECT_EQ(count(players[i], ZoneNames::GRAVE, "Test Bear"), 1) << "a non-matching card stays";
    }

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::GRAVE, "Test Elf"), 2);
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Elf"), 0);
    }
}

} // namespace
