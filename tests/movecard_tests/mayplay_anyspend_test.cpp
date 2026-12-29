/** @file mayplay_anyspend_test.cpp
 *  @brief W24-2: MayPlay spend-as-any-color (MaySpendManaAsAnyColor$ True) pays a cost across colors;
 * a plain MayPlay line does not. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"anycrypt",
     "Name:Test Any Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.YouOwn+nonLand | "
     "AffectedZone$ Graveyard | MayPlay$ True | MaySpendManaAsAnyColor$ True\n"},
    {"plaincrypt", "Name:Test Plain Crypt\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ "
                   "Card.YouOwn+nonLand | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"giant", "Name:Test Giant\nManaCost:R R\nTypes:Creature Giant\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Any Crypt", "Test Plain Crypt", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MayplayAnyspendTest : public ::testing::Test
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
};

static Server_Counter *counter(Server_Player *player, const QString &name)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            return c;
        }
    }
    return nullptr;
}

// MaySpendManaAsAnyColor$ True on a MayPlay static lets green mana pay a red cost, and undo restores the pool.
TEST_F(MayplayAnyspendTest, AnyColorPermissionLetsGreenPayRed)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Any Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Counter *g = counter(p, "g");
    ASSERT_NE(g, nullptr);
    (void)g->setCount(2);
    ASSERT_EQ(g->getCount(), 2);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    CardToMove move;
    move.set_card_id(giant->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::STACK), 0, 0), Response::RespOk);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    Command_PayCost cmd;
    cmd.set_card_id(giant->getId());
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges2), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_TRUE(re->paid());
    EXPECT_EQ(g->getCount(), 0);
    GameEventStorage undo;
    Command_UndoMana um;
    ResponseContainer rc2(0);
    ASSERT_EQ(p->cmdUndoMana(um, rc2, undo), Response::RespOk);
    EXPECT_EQ(g->getCount(), 2);
}

// A plain MayPlay line gives no color freedom: green does not pay red, and the refusal changes nothing.
TEST_F(MayplayAnyspendTest, PlainPermissionDoesNotPayAcrossColors)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Plain Crypt");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Counter *g = counter(p, "g");
    ASSERT_NE(g, nullptr);
    (void)g->setCount(2);
    ASSERT_EQ(g->getCount(), 2);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    CardToMove move;
    move.set_card_id(giant->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::STACK), 0, 0), Response::RespOk);
    serverrules::playPermissionsOf(game, server.library, p->getPlayerId());
    Command_PayCost cmd;
    cmd.set_card_id(giant->getId());
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges2), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    EXPECT_TRUE(!re || !re->paid());
    EXPECT_EQ(g->getCount(), 2);
}

} // namespace
