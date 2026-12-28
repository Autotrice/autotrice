/** @file loyalty_x_test.cpp
 *  @brief LOYALTY-X: planeswalker abilities whose cost is SubCounter<X/LOYALTY>. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
               "A:AB$ GainLife | Cost$ SubCounter<X/LOYALTY> | Planeswalker$ True | Ultimate$ True | LifeAmount$ X\n"
               "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"
               "SVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class LoyaltyXTest : public ActivateAbilityTest
{
protected:
    static int loyaltyOf(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *walker()
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Walker"));
        GameEventStorage ges;
        game->applyEnterReplacements(ges);
        return card;
    }

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges, bool payCost, int x = -1)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        if (x >= 0) {
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode payToken(GameEventStorage &ges, int x = -1)
    {
        Command_PayCost pay;
        pay.set_card_id(stackTop()->getId());
        if (x >= 0) {
            pay.set_x(x);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPayCost(pay, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

TEST_F(LoyaltyXTest, TheAnnouncedXIsPaidInCountersAndReadByTheEffect)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true, 3), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 1);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 3);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(token, ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(LoyaltyXTest, WithoutPayCostTheXSentWithTheActivationIsStillPaid)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, false, 2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 2);
    EXPECT_EQ(stackTop()->getXPaid(), 2);
}

TEST_F(LoyaltyXTest, XAboveTheLoyaltyCountersIsRefusedAndNothingChanges) // CR 606.6
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true, 5), Response::RespOk); // the ability is announced, the cost is not paid
    EXPECT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(stackTop()->getXPaid(), -1);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED).contains(QStringLiteral("X")));
    // The refused payment used up nothing: the right X pays the same ability afterwards.
    GameEventStorage ges2;
    ASSERT_EQ(payToken(ges2, 4), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 0);
    EXPECT_EQ(stackTop()->getXPaid(), 4);
}

TEST_F(LoyaltyXTest, ANegativeOrMissingXIsNotPaid)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true), Response::RespOk); // no x sent
    EXPECT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(stackTop()->getXPaid(), -1);
    Command_PayCost pay;
    pay.set_card_id(stackTop()->getId());
    pay.set_x(-2);
    ResponseContainer rc(0);
    GameEventStorage ges2;
    players[0]->cmdPayCost(pay, rc, ges2);
    EXPECT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(stackTop()->getXPaid(), -1);
}

TEST_F(LoyaltyXTest, XZeroPaysNothingButUsesTheTurnsLoyaltyAbility)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true, 0), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(stackTop()->getXPaid(), 0);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(stackTop(), ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    GameEventStorage ges3;
    EXPECT_NE(activate(card, 1, ges3, true), Response::RespOk); // one loyalty ability per turn
    EXPECT_EQ(loyaltyOf(card), 4);
}

TEST_F(LoyaltyXTest, UndoingThePaymentGivesBackTheCountersTheXAndTheTurnsActivation)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true, 3), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_EQ(loyaltyOf(card), 1);
    GameEventStorage ges2;
    ASSERT_EQ(undoMana(players[0], ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(token->getXPaid(), -1);
    // The turn's loyalty activation is given back too: the same token pays again with another X.
    GameEventStorage ges3;
    ASSERT_EQ(payToken(ges3, 2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 2);
}
} // namespace
