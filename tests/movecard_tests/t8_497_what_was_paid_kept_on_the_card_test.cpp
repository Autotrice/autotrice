/** @file t8_497_what_was_paid_kept_on_the_card_test.cpp
 *  @brief Tests for `Tapped$CardPower`: a tapXType cost records the creature tapped, its power is read as the
 *         ability resolves (last known if it left), undo clears it, and `Other` never lets an ability tap its own
 *         source. Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// The global `RNG_Abstract *rng` is defined once in movecard_rng.cpp (grouped build), not here.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // Made-up cards in Forge syntax: an artifact that taps a creature and draws cards equal to its power.
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ tapXType<1/Creature> | NumCards$ "
               "X\nSVar:X:Tapped$CardPower\n"},
    {"imp", "Name:Test Imp\nManaCost:1 R\nTypes:Creature Imp\nPT:2/2\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Brute\nPT:4/4\n"},
    // Impelled Giant's shape: pump itself by the power of the red creature tapped.
    {"giant", "Name:Test Giant\nManaCost:4 R R\nTypes:Creature Giant\nPT:3/3\n"
              "A:AB$ Pump | Cost$ tapXType<1/Creature.Red+Other/other red creature> | Defined$ Self | NumAtt$ "
              "+X\nSVar:X:Tapped$CardPower\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tapper", "Test Brute", "Test Giant", "Test Imp"}) {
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

class TappedCostTest : public ::testing::Test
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

    /// Activates ability 0 of @p source with pay_cost and the given X; returns the token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, int x, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        if (x >= 0) { // unused here
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
        return notices.isEmpty() ? nullptr : zone(player, ZoneNames::STACK)->getCard(notices.first().card_id());
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

QStringList supportReasons(const char *text)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

/// Pays the pending tap pick with @p creature.
void answerPick(Server_Game *game, Server_Player *p, const Server_Card *creature)
{
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(creature->getId())}, answerEvents),
        Response::RespOk);
}

} // namespace

TEST_F(TappedCostTest, TappedCreaturePowerIsReadAndUndoClearsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, tapper, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, brute);
    EXPECT_TRUE(brute->getTapped());
    ASSERT_TRUE(token->getPaidTapped().has_value());
    ASSERT_EQ(token->getPaidTapped()->size(), 1);
    EXPECT_EQ(token->getPaidTapped()->first().power, 4);

    // CR 608.2h: the creature is still on the battlefield, so the power it has as the ability resolves counts.
    brute->setPT(QStringLiteral("9/9"));
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 9);
}

TEST_F(TappedCostTest, ATappedCreatureThatLeftIsReadAsItWasTapped)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, tapper, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, brute);
    ASSERT_TRUE(brute->getTapped());

    // It leaves before the ability resolves: its last known power (as it was tapped) is used.
    move(p, brute, ZoneNames::TABLE, ZoneNames::GRAVE);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 4);
}

TEST_F(TappedCostTest, UndoUntapsAndClearsTheFacts)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, tapper, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, brute);
    ASSERT_TRUE(brute->getTapped());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(brute->getTapped());
    EXPECT_FALSE(token->getPaidTapped().has_value());
}

// `Other` / a colour word in tapXType<> are enforced: the prompt is answered with a creature the cost does not allow.
TEST_F(TappedCostTest, TheSourceItselfCannotBeTappedForAnOtherCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *giant = put(p, "Test Giant");
    put(p, "Test Imp");
    ASSERT_NE(giant, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, giant, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage badEvents;
    EXPECT_NE(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(giant->getId())}, badEvents),
              Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
    EXPECT_FALSE(token->getPaidTapped().has_value());
}

TEST_F(TappedCostTest, ACreatureOfTheWrongColourCannotPayARedCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *giant = put(p, "Test Giant");
    Server_Card *brute = put(p, "Test Brute"); // green
    put(p, "Test Imp");
    ASSERT_NE(giant, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, giant, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage badEvents;
    EXPECT_NE(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(brute->getId())}, badEvents),
              Response::RespOk);
    EXPECT_FALSE(brute->getTapped());
}

TEST_F(TappedCostTest, AnotherRedCreaturePaysAnOtherCostAndPumpsTheSource)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *giant = put(p, "Test Giant");
    Server_Card *imp = put(p, "Test Imp");
    ASSERT_NE(giant, nullptr);
    ASSERT_NE(imp, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, giant, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, imp);
    EXPECT_TRUE(imp->getTapped());
    EXPECT_FALSE(giant->getTapped());
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1); // +2/+0: the Imp's power, on the Giant
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, giant->getId());
    EXPECT_EQ(game->getEotBuffs().first().addPower, 2);
}

TEST(TappedCostSupport, RealCardShapesAreAutomated)
{
    EXPECT_TRUE(
        supportReasons(
            "Name:Impelled Giant\nManaCost:4 R R\nTypes:Creature Giant Warrior\nPT:3/3\nK:Trample\n"
            "A:AB$ Pump | Cost$ tapXType<1/Creature.Red+Other/other red creature> | Defined$ Self | NumAtt$ +X\n"
            "SVar:X:Tapped$CardPower\n")
            .isEmpty());
    EXPECT_TRUE(
        supportReasons("Name:Keldon Battlewagon\nManaCost:5\nTypes:Artifact Creature Juggernaut\nPT:0/3\nK:Trample\n"
                       "A:AB$ Pump | Cost$ tapXType<1/Creature> | NumAtt$ +X\nSVar:X:Tapped$CardPower\n")
            .isEmpty());
    EXPECT_TRUE(
        supportReasons(
            "Name:Unerring Sling\nManaCost:3\nTypes:Artifact\n"
            "A:AB$ DealDamage | Cost$ 3 T tapXType<1/Creature> | ValidTgts$ Creature.attacking+withFlying | NumDmg$ X\n"
            "SVar:X:Tapped$CardPower\n")
            .isEmpty());
}
