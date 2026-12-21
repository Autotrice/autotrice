/** @file fix_2307_castsa_xpaid_gate_test.cpp
 *  @brief #2307: a SpellCast gate `CheckSVar$ CastSA>Count$xPaid` waits for the paid event and reads the X the
 *         payment recorded, so X=0 offers no copy trigger and X=2 offers it with amount 2. Plumb the Forbidden's
 *         shape (`Cost$ 1 B Sac<X/Creature>`) is used; the sacrifice itself is the player's by hand. Scripts are
 *         made-up cards in Forge's syntax.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // #2307: Plumb the Forbidden's shape. The copy trigger is gated on the X paid, which the sacrifice cost sets;
    // the effect reads the same X so a wrong offer is visible.
    {"plumb", "Name:Test Plumb\nManaCost:1 B\nTypes:Instant\n"
              "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigGain | CheckSVar$ CastSA>Count$xPaid\n"
              "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
              "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | NumCards$ 1\n"
              "SVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Plumb", "Test Plumb", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastSaXPaidGateTest : public ::testing::Test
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

    void startGame()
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
                          .automateCardEffects = true};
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
        game->setActivePhase(3); // first main phase: sorcery-speed casts are allowed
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Pays the mana part with X announced; the sacrifice part is the player's by hand.
    static Response::ResponseCode pay(Server_Player *player, Server_Card *spell, int x, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_x(x);
        auto *m = cmd.mutable_payment();
        m->set_b(1);
        m->set_c(1);
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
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

    static QList<Server_Card *> offeredTriggers(Server_Player *player)
    {
        QList<Server_Card *> offers;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offers.append(card);
            }
        }
        return offers;
    }
};

TEST_F(CastSaXPaidGateTest, ZeroXOffersNoCopyTrigger)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Plumb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "b", 1);
    setPool(p, "x", 1);
    // The cast event alone does not judge the gate: X is chosen when the cost is paid.
    GameEventStorage cast;
    game->offerTriggers(cast);
    EXPECT_TRUE(offeredTriggers(p).isEmpty()) << "the gate waits for the paid event";

    GameEventStorage ges;
    ASSERT_EQ(pay(p, spell, 0, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(spell->getXPaid(), 0);
    EXPECT_TRUE(offeredTriggers(p).isEmpty()) << "X=0: nothing was sacrificed, no copy trigger";
}

TEST_F(CastSaXPaidGateTest, PaidXOffersTheCopyTriggerWithThatX)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Plumb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "b", 1);
    setPool(p, "x", 1);
    GameEventStorage ges;
    ASSERT_EQ(pay(p, spell, 2, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(spell->getXPaid(), 2);
    const QList<Server_Card *> offers = offeredTriggers(p);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getXPaid(), 2) << "the offer carries the paid X";
    const int life = lifeOf(p);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, offers.first(), resolveGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p), life + 2) << "the effect read the paid X";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p), life);
}

TEST_F(CastSaXPaidGateTest, AnUnpaidCastOffersNothing)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Plumb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    game->offerTriggers(ges);
    EXPECT_EQ(spell->getXPaid(), -1);
    EXPECT_TRUE(offeredTriggers(p).isEmpty()) << "a manual cast leaves X unknown, so the trigger stays manual";
}

} // namespace
