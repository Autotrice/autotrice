/** @file train_t8_537_compleated_loyalty_lowered_for_phyrexian_paid_test.cpp
 *  @brief Compleated: a planeswalker cast with Phyrexian symbols paid with life enters with 2 fewer loyalty counters
 *         for each. Paid with mana, a copy/token, or a manual cast keeps all of it. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"ajani", "Name:Test Ajani\nManaCost:GWP\nTypes:Legendary Planeswalker Ajani\nLoyalty:4\nK:Compleated\n"},
    {"nahiri", "Name:Test Nahiri\nManaCost:GWP GWP\nTypes:Legendary Planeswalker Nahiri\nLoyalty:5\nK:Compleated\n"},
    {"plain", "Name:Test Plain Walker\nManaCost:GWP\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ajani", "Test Nahiri", "Test Plain Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CompleatedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        keepAllOpeningHands(game);
        game->setActivePhase(3);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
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

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                c->setCount(value);
                return;
            }
        }
        ADD_FAILURE() << "no pool " << name.toStdString();
    }

    /// Pays the spell's cost: @p life is the life sent for Phyrexian symbols, @p white the white mana.
    static bool pay(Server_Player *player, const Server_Card *spell, int life, int white)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        auto *m = cmd.mutable_payment();
        m->set_w(white);
        m->set_u(0);
        m->set_b(0);
        m->set_r(0);
        m->set_g(0);
        m->set_c(0);
        if (life > 0) {
            cmd.set_life(life);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPayCost(cmd, rc, ges) == Response::RespOk;
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int loyalty(const Server_Card *card)
    {
        return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("loyalty")));
    }
};

TEST_F(CompleatedTest, PhyrexianSymbolPaidWithLifeLowersLoyaltyByTwoAndUndoRestoresIt)
{
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Ajani", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, 2, 0));
    EXPECT_EQ(p->getLifeTotal(), 38);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    Server_Card *walker = onTable(p, "Test Ajani");
    ASSERT_NE(walker, nullptr);
    EXPECT_EQ(loyalty(walker), 2);

    // Undoing the resolve puts the card back on the stack; undoing the payment gives the life back.
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(onTable(p, "Test Ajani"), nullptr);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr);
    Command_UndoMana undoMana;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(p->cmdUndoMana(undoMana, rc2, ges2), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(CompleatedTest, PhyrexianSymbolPaidWithManaKeepsFullLoyalty)
{
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Ajani", ZoneNames::STACK);
    setPool(p, "w", 1);
    ASSERT_TRUE(pay(p, spell, 0, 1));
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    ASSERT_NE(onTable(p, "Test Ajani"), nullptr);
    EXPECT_EQ(loyalty(onTable(p, "Test Ajani")), 4);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(CompleatedTest, EachSymbolPaidWithLifeTakesTwoMore)
{
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Nahiri", ZoneNames::STACK);
    ASSERT_TRUE(pay(p, spell, 4, 0));
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    ASSERT_NE(onTable(p, "Test Nahiri"), nullptr);
    EXPECT_EQ(loyalty(onTable(p, "Test Nahiri")), 1);
}

TEST_F(CompleatedTest, ManualCastLeavesLoyaltyToThePlayers)
{
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Ajani", ZoneNames::STACK);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    ASSERT_NE(onTable(p, "Test Ajani"), nullptr);
    EXPECT_EQ(loyalty(onTable(p, "Test Ajani")), 4);
}

TEST_F(CompleatedTest, APermanentThatWasNotCastIsNotLowered)
{
    Server_Player *p = players[0];
    Server_Card *walker = put(p, "Test Ajani", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    // Put onto the battlefield without being cast: it gets what any such walker gets, and no Compleated reduction.
    Server_Card *plain = put(p, "Test Plain Walker", ZoneNames::TABLE);
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(loyalty(walker), loyalty(plain));
    EXPECT_EQ(walker->getSpentFrom().phyrexianLife, 0);
}

TEST_F(CompleatedTest, WithoutCompleatedLifePaymentKeepsLoyalty)
{
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plain Walker", ZoneNames::STACK);
    ASSERT_TRUE(pay(p, spell, 2, 0));
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    ASSERT_NE(onTable(p, "Test Plain Walker"), nullptr);
    EXPECT_EQ(loyalty(onTable(p, "Test Plain Walker")), 4);
}

} // namespace
