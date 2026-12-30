/** @file t8_dice_cost_roll_x_p2_test.cpp
 *  @brief `Cost$ RollDice<1/SIDES/NAME>` on an activated ability: the server rolls the die while paying, the result is
 *         the ability's SVar NAME (Clay Golem's X), and a payment that rolled a die can't be undone. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int next = 1;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(std::clamp(int(next), min, max));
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
    // Made-up card: Clay Golem's shape (the roll is the cost, X is the roll), without the mana.
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:4/4\n"
              "A:AB$ PutCounter | Cost$ RollDice<1/8/X> | Monstrosity$ X\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Golem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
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

std::string refusals(const GameEventStorage &ges)
{
    std::string text;
    for (const Event_GameLogNotice &notice : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
        text += notice.reason() + "; ";
    }
    return text;
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int x = -1; ///< the X to pay; negative sends none
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class DiceCostRollXTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// A client's Command_ActivateAbility (ability 0, pay_cost) through the command dispatcher, as a real client sends
    /// it.
    static Response::ResponseCode activate(Server_Player *player, const Server_Card *source, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }
};

} // namespace

TEST_F(DiceCostRollXTest, PayingRollsTheDieAndTheResultIsTheAbilitysX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *golem = put(p, "Test Golem");
    ASSERT_NE(golem, nullptr);
    testRng.next = 5;

    GameEventStorage ges;
    ASSERT_EQ(activate(p, golem, ges), Response::RespOk) << refusals(ges);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack[0]->getCostRollResult(), 5);
    EXPECT_EQ(stack[0]->getCostRollName(), QStringLiteral("X"));
    int rolls = 0;
    for (const auto *item : ges.getGameEventList()) {
        rolls += item->getGameEvent().HasExtension(Event_RollDie::ext) ? 1 : 0;
    }
    EXPECT_EQ(rolls, 1) << "the roll is announced";

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, stack[0], resolveGes), Response::RespOk);
    EXPECT_EQ(golem->getCounter(golem->counterIdForType(QStringLiteral("P1P1"))), 5);
}

TEST_F(DiceCostRollXTest, ARollOfOneIsOneCounter)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *golem = put(p, "Test Golem");
    ASSERT_NE(golem, nullptr);
    testRng.next = 1;
    GameEventStorage ges;
    ASSERT_EQ(activate(p, golem, ges), Response::RespOk) << refusals(ges);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, stack[0], resolveGes), Response::RespOk);
    EXPECT_EQ(golem->getCounter(golem->counterIdForType(QStringLiteral("P1P1"))), 1);
}

TEST_F(DiceCostRollXTest, ThePaymentCantBeUndoneOnceTheDieIsRolled)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *golem = put(p, "Test Golem");
    ASSERT_NE(golem, nullptr);
    testRng.next = 3;
    GameEventStorage ges;
    ASSERT_EQ(activate(p, golem, ges), Response::RespOk) << refusals(ges);

    GameEventStorage undoEvents;
    EXPECT_NE(undoMana(p, undoEvents), Response::RespOk) << "no rerolls";
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack[0]->getCostRollResult(), 3);
}

TEST(DiceCostRollXRules, OnlyAnActivatedAbilitysPaymentAcceptsTheRollPart)
{
    const rules::Cost cost = rules::Cost::parse(QStringLiteral("6 RollDice<1/8/X>"));
    ASSERT_EQ(cost.parts.size(), 1);
    EXPECT_TRUE(cost.parts[0].isRollDice());
    EXPECT_EQ(cost.parts[0].rollSides(), 8);
    EXPECT_TRUE(cost.unsupportedReasons(true).isEmpty());
    EXPECT_TRUE(cost.unsupportedReasons().contains(QStringLiteral("cost:RollDice"))) << "alt, mana and unless costs";
    EXPECT_FALSE(rules::Cost::parse(QStringLiteral("RollDice<2/8/X>")).parts[0].isRollDice()) << "two dice";
    EXPECT_FALSE(rules::Cost::parse(QStringLiteral("RollDice<1/8/1X>")).parts[0].isRollDice()) << "bad name";
    EXPECT_FALSE(rules::Cost::parse(QStringLiteral("RollDice<1/1/X>")).parts[0].isRollDice()) << "a one-sided die";
}

TEST(DiceCostRollXRules, PlanningAcceptsTheRollPartOnlyWhenAllowedAndOnlyOnce)
{
    rules::ManaPool pool;
    const rules::Cost one = rules::Cost::parse(QStringLiteral("RollDice<1/8/X>"));
    EXPECT_EQ(rules::planPayment(one, pool, 0).status, rules::PaymentPlan::Unsupported) << "spell, unless, alt";
    EXPECT_NE(rules::planPayment(one, pool, 0, {}, {}, true).status, rules::PaymentPlan::Unsupported);
    const rules::Cost two = rules::Cost::parse(QStringLiteral("RollDice<1/8/X> RollDice<1/6/Y>"));
    EXPECT_EQ(rules::planPayment(two, pool, 0, {}, {}, true).status, rules::PaymentPlan::Unsupported) << "two dice";
    EXPECT_FALSE(rules::checkPayment(one, pool, {}).isEmpty());
}
