/** @file x_paid_test.cpp
 *  @brief Tests for X-PAID: the payer chooses X in Command_PayCost / Command_ActivateAbility, the cost is
 *         charged with it, the stack item records it and `Count$xPaid` reads it when the item resolves. A cast
 *         the server did not pay for leaves X manual. Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by the linked server library; the fixture assigns it in SetUp.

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
    {"insight", "Name:Test Insight\nManaCost:X U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"well", "Name:Test Well\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ X | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"hydra",
     "Name:Test Goldvein Hydra\nManaCost:X G\nTypes:Creature Hydra\nPT:0/0\nK:etbCounter:P1P1:X\nSVar:X:Count$xPaid\n"},
    {"librarian",
     "Name:Test Wan Shi Tong\nManaCost:X U U\nTypes:Creature Bird Spirit\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigPut\n"
     "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:Count$xPaid\n"},
    {"opener", "Name:Test Opener\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ X\n"
               "SVar:X:Count$StartingPlayer.2.0\n"},
    {"turnkeeper", "Name:Test Turnkeeper\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ X\n"
                   "SVar:X:Count$YourTurns\n"},
    {"nightowl", "Name:Test Night Owl\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ X\n"
                 "SVar:X:Count$Night.2.0\n"},
    {"dawn", "Name:Test Dawnbringer\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ X\n"
             "SVar:X:Count$InOwnMainPhase.1.0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Insight", "Test Well", "Test Goldvein Hydra", "Test Wan Shi Tong", "Test Opener",
                             "Test Turnkeeper", "Test Night Owl", "Test Night Owl", "Test Dawnbringer"}) {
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

class XPaidTest : public ::testing::Test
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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
        if (x >= 0) {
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

TEST_F(XPaidTest, ChosenXIsChargedRecordedAndReadAtResolve)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Insight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "u", 1);
    setPool(p, "g", 2);

    GameEventStorage previewEvents;
    Paid preview = pay(p, spell, previewEvents, Pay{.preview = true, .x = 2});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.cost(), "2 U");
    EXPECT_EQ(preview.response.x_paid(), 2);
    EXPECT_EQ(preview.response.status(), Response_PayCost::FORCED);
    EXPECT_FALSE(preview.response.paid());
    EXPECT_EQ(spell->getXPaid(), -1) << "a preview records nothing";
    EXPECT_EQ(pool(p, "g"), 2);

    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.x = 2});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "u") + pool(p, "g"), 0);
    EXPECT_EQ(spell->getXPaid(), 2);

    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 2) << "Count$xPaid read the recorded X";
}

TEST_F(XPaidTest, UndoClearsTheRecordedX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Insight", ZoneNames::STACK);
    setPool(p, "u", 1);
    setPool(p, "g", 3);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.x = 3}).response.paid());
    EXPECT_EQ(spell->getXPaid(), 3);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), -1);
    EXPECT_EQ(pool(p, "g"), 3);
    EXPECT_EQ(pool(p, "u"), 1);
}

TEST_F(XPaidTest, WithoutXTheCostAndTheAmountStayManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Insight", ZoneNames::STACK);
    setPool(p, "u", 1);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid unpriced = pay(p, spell, ges);
    ASSERT_EQ(unpriced.code, Response::RespOk);
    EXPECT_EQ(unpriced.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(unpriced.response.paid());
    EXPECT_TRUE(unpriced.hasIssueContaining("send x"));

    // Paid by hand as chosen: the server never learned X, so the draw is not automated.
    Paid byHand = pay(p, spell, ges, Pay{.hasPayment = true, .u = 1, .g = 2});
    EXPECT_TRUE(byHand.response.paid());
    EXPECT_EQ(spell->getXPaid(), -1);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    resolve(p, spell, resolveEvents);
    EXPECT_EQ(handSize(p), before) << "X stays manual";
}

TEST_F(XPaidTest, AnAbilityTokenCarriesTheXItWasActivatedWith)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *well = put(p, "Test Well");
    ASSERT_NE(well, nullptr);
    setPool(p, "g", 3);
    GameEventStorage ges;
    Server_Card *token = activate(p, well, 3, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 3);
    EXPECT_EQ(pool(p, "g"), 0);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3);
}

TEST_F(XPaidTest, AnAbilityActivatedWithoutXLeavesItManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *well = put(p, "Test Well");
    setPool(p, "g", 3);
    GameEventStorage ges;
    Server_Card *token = activate(p, well, -1, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), -1);
    EXPECT_EQ(pool(p, "g"), 3) << "nothing charged";
}

TEST_F(XPaidTest, TheXIsForgottenWhenTheCardLeavesTheStackAndBattlefield)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Insight", ZoneNames::STACK);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.x = 1}).response.paid());
    ASSERT_EQ(spell->getXPaid(), 1);
    move(p, spell, ZoneNames::STACK, ZoneNames::TABLE);
    EXPECT_EQ(spell->getXPaid(), 1) << "kept on the battlefield, for enters-the-battlefield effects";
    move(p, spell, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(spell->getXPaid(), -1);
}

TEST_F(XPaidTest, CreatureEtbCounterAndSelfEtbTriggerReadPaidX)
{
    startGame();
    Server_Player *p = players[0];

    auto resolveViaCommand = [&](Server_Card *card) {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->processGameCommand(cmd, rc, ges), Response::RespOk);
    };

    Server_Card *hydra = put(p, "Test Goldvein Hydra", ZoneNames::STACK);
    ASSERT_NE(hydra, nullptr);
    setPool(p, "g", 4);
    GameEventStorage gesHydra;
    ASSERT_TRUE(pay(p, hydra, gesHydra, Pay{.x = 3}).response.paid());
    resolveViaCommand(hydra);
    EXPECT_EQ(hydra->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(hydra->getCounter(hydra->counterIdForType("P1P1")), 3);

    Server_Card *bird = put(p, "Test Wan Shi Tong", ZoneNames::STACK);
    ASSERT_NE(bird, nullptr);
    setPool(p, "u", 2);
    setPool(p, "g", 4);
    GameEventStorage gesBird;
    ASSERT_TRUE(pay(p, bird, gesBird, Pay{.x = 4}).response.paid());
    resolveViaCommand(bird);
    EXPECT_EQ(bird->getZone()->getName(), ZoneNames::TABLE);

    Server_Card *triggerOffer = nullptr;
    for (Server_Card *stackCard : zone(p, ZoneNames::STACK)->getCards()) {
        if (stackCard->isOfferedTrigger() && stackCard->getOfferedTriggerSource() == bird) {
            triggerOffer = stackCard;
            break;
        }
    }
    ASSERT_NE(triggerOffer, nullptr) << "ETB trigger offer created for Wan Shi Tong";
    EXPECT_EQ(triggerOffer->getXPaid(), 4);
    resolveViaCommand(triggerOffer);
    EXPECT_EQ(bird->getCounter(bird->counterIdForType("P1P1")), 4);
}

// Count$StartingPlayer / Count$YourTurns / Count$Night read the running game's state, filled into the board.
TEST_F(XPaidTest, GameFactsFillStartingPlayerTurnsAndNight)
{
    startGame();
    Server_Player *p = players[0];
    const int me = p->getPlayerId();
    const auto resolveActivated = [&](const char *name) {
        Server_Card *permanent = put(p, QLatin1String(name));
        EXPECT_NE(permanent, nullptr);
        const int before = handSize(p);
        GameEventStorage ges;
        Server_Card *token = activate(p, permanent, -1, ges);
        EXPECT_NE(token, nullptr);
        GameEventStorage resolveEvents;
        EXPECT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
        return handSize(p) - before;
    };

    EXPECT_EQ(resolveActivated("Test Opener"), game->getStartingPlayer() == me ? 2 : 0);
    const int turns = game->getTurnsTaken(me);
    EXPECT_GT(turns, 0);
    EXPECT_EQ(resolveActivated("Test Turnkeeper"), turns);

    game->setDayTime(Server_Game::DayTime::Night);
    EXPECT_EQ(resolveActivated("Test Night Owl"), 2);
    game->setDayTime(Server_Game::DayTime::Day);
    EXPECT_EQ(resolveActivated("Test Night Owl"), 0);

    const int phase = game->getActivePhase();
    const bool ownMain = game->getActivePlayer() == me && (phase == 3 || phase == 9);
    EXPECT_EQ(resolveActivated("Test Dawnbringer"), ownMain ? 1 : 0);
}

} // namespace
