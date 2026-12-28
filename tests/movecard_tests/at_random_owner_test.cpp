/** @file at_random_owner_test.cpp
 *  @brief Tests for param:ChangeZone.AtRandom: an untargeted hand or graveyard ChangeZone with AtRandom$ True picks the
 *         cards itself (server RNG, kept on the spell) and asks nobody. Made-up scripts.
 *  @ingroup Tests
 */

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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"own", "Name:Test Own Regrow\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Hidden$ True | AtRandom$ True | DefinedPlayer$ You | Mandatory$ True | ChangeNum$ 1\n"},
    {"many", "Name:Test Own Many\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Hidden$ True | AtRandom$ True | DefinedPlayer$ You | Mandatory$ True | ChangeNum$ 5\n"},
    {"zero", "Name:Test Own Zero\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Hidden$ True | AtRandom$ True | DefinedPlayer$ You | Mandatory$ True | ChangeNum$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"hand", "Name:Test Own Discard\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True | DefinedPlayer$ You | Mandatory$ True | ChangeNum$ 2\n"},
    {"opp", "Name:Test Opp Discard\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True | DefinedPlayer$ Opponent | Mandatory$ True | ChangeNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Own Regrow", "Test Own Many", "Test Own Zero", "Test Own Discard", "Test Opp Discard"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AtRandomOwnerTest : public ::testing::Test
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}


static std::vector<int> ids(Server_Player *p, const char *z)
{
    std::vector<int> out;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        out.push_back(c->getId());
    }
    std::sort(out.begin(), out.end());
    return out;
}

static void drawThree(Server_Player *p)
{
    for (int i = 0; i < 3; ++i) {
        CardToMove draw;
        draw.set_card_id(0);
        GameEventStorage drawEvents;
        ASSERT_EQ(p->moveCard(drawEvents, p->getZones().value(ZoneNames::DECK), {&draw},
                              p->getZones().value(ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
}

TEST_F(AtRandomOwnerTest, ThreePlayersOnlyTheCastersGraveyardIsUsedAndUndoRestoresIt)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    const auto grave0 = ids(players[0], ZoneNames::GRAVE);
    const auto grave1 = ids(players[1], ZoneNames::GRAVE);
    const auto grave2 = ids(players[2], ZoneNames::GRAVE);
    const auto hand1 = ids(players[1], ZoneNames::HAND);
    const auto deck1 = ids(players[1], ZoneNames::DECK);
    CAST(spell, "Test Own Regrow", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(ids(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(ids(players[2], ZoneNames::GRAVE), grave2);
    EXPECT_EQ(ids(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(ids(players[1], ZoneNames::DECK), deck1) << "another player's hidden zones are untouched";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE), grave0);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(AtRandomOwnerTest, ACountLargerThanTheZoneTakesEveryMatchingCardAndUndoReturnsThem)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    const auto grave0 = ids(players[0], ZoneNames::GRAVE);
    CAST(spell, "Test Own Many", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Bear"), 2);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE), grave0);
}

TEST_F(AtRandomOwnerTest, AComputedCountOfZeroMovesNothingAndAsksNobody)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    CAST(spell, "Test Own Zero", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(AtRandomOwnerTest, AHandPickTakesFromTheCastersHandOnlyAndUndoRestoresIt)
{
    startGame();
    drawThree(players[0]);
    drawThree(players[1]);
    CAST(spell, "Test Own Discard", players[0]);
    const auto hand0 = ids(players[0], ZoneNames::HAND);
    const auto hand1 = ids(players[1], ZoneNames::HAND);
    const auto hand2 = ids(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(ids(players[0], ZoneNames::HAND).size(), hand0.size() - 2);
    EXPECT_EQ(ids(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(ids(players[2], ZoneNames::HAND), hand2);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(AtRandomOwnerTest, DefinedPlayerOpponentTakesOneCardFromEachOpponentsHandNotTheCasters)
{
    startGame();
    drawThree(players[1]);
    drawThree(players[2]);
    CAST(spell, "Test Opp Discard", players[0]);
    const auto hand0 = ids(players[0], ZoneNames::HAND);
    const int hand1 = int(ids(players[1], ZoneNames::HAND).size());
    const int hand2 = int(ids(players[2], ZoneNames::HAND).size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(int(ids(players[1], ZoneNames::HAND).size()), hand1 - 1);
    EXPECT_EQ(int(ids(players[2], ZoneNames::HAND).size()), hand2 - 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(int(ids(players[1], ZoneNames::HAND).size()), hand1);
    EXPECT_EQ(int(ids(players[2], ZoneNames::HAND).size()), hand2);
}

} // namespace
