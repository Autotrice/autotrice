/** @file static_optional_cost_test.cpp
 *  @brief STATIC-OPTIONAL-COST: a `Mode$ OptionalCost` static (Defiler cycle) keeps auto-pay off for the spells it
 *         covers, since whether the life is paid is the payer's choice; a manual payment still goes through and
 *         undoes as one step. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    {"defiler",
     "Name:Test Defiler\nManaCost:3 G G\nTypes:Creature Wurm\nPT:6/6\nK:Trample\n"
     "S:Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | Cost$ PayLife<2> | "
     "ReduceColor$ G | Description$ Pay 2 life, G less.\n"},
    {"giant", "Name:Test Giant\nManaCost:G G\nTypes:Creature Giant\nPT:4/4\n"},
    {"leader", "Name:Test Leader\nManaCost:1 W U\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"gainer",
     "Name:Test Gainer\nManaCost:G\nTypes:Instant\n"
     "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ Blight<1> | "
     "Description$ You may blight 1.\n"
     "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBBonus\n"
     "SVar:DBBonus:DB$ GainLife | LifeAmount$ 4 | Condition$ OptionalCost | ConditionOptionalPaid$ True | "
     "SubAbility$ DBPenalty\n"
     "SVar:DBPenalty:DB$ LoseLife | LifeAmount$ 2 | Condition$ OptionalCost | ConditionOptionalPaid$ False\n"},
    {"counter", "Name:Test Counted\nManaCost:G\nTypes:Instant\n"
                "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ 2 R\n"
                "A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$OptionalGenericCostPaid.5.2\n"},
    {"nozone", "Name:Test NoZone\nManaCost:G\nTypes:Instant\n"
               "S:Mode$ OptionalCost | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ 2 R\n"
               "A:SP$ GainLife | LifeAmount$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name : {"Test Defiler", "Test Giant", "Test Leader", "Test Bolt", "Test Gainer", "Test Counted",
                             "Test NoZone", "Test Plain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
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
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    int life = -1;               ///< life to pay with the payment; -1 leaves it to the cost
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class StaticOptionalCostTest : public ::testing::Test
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
            cmd.set_deck(makeDeck(commander));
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
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
            if (p.life >= 0) {
                cmd.set_life(p.life);
            }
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
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Answers the open "was the additional cost paid?" prompt with option @p index (0 paid, 1 not paid); negative
    /// cancels it.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(StaticOptionalCostTest, CoveredSpellIsNotPricedAutomatically)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Defiler");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid paid = pay(p, giant, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_TRUE(paid.hasIssueContaining("Test Defiler"));
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(pool(p, "g"), 2);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(StaticOptionalCostTest, ManualPaymentOfCoveredSpellGoesThroughAndUndoes)
{
    // The Defiler's choice made by hand: pay 2 life, so the {G}{G} Giant costs {G}. The server doesn't price a covered
    // spell, so it takes the payment as chosen.
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Defiler");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid paid = pay(p, giant, ges, Pay{.hasPayment = true, .g = 1, .life = 2});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(p->getLifeTotal(), 38);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 2);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(StaticOptionalCostTest, UncoveredSpellAndOpponentsStaticDoNotVeto)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Defiler");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK); // not a permanent, not green
    setPool(p, "r", 1);
    GameEventStorage ges;
    Paid paid = pay(p, bolt, ges);
    EXPECT_EQ(paid.response.status(), Response_PayCost::FORCED);
    EXPECT_TRUE(paid.response.paid());

    Server_Card *leader = put(p, "Test Leader", ZoneNames::STACK); // a white permanent: not green
    setPool(p, "w", 2);
    setPool(p, "u", 1);
    Paid white = pay(p, leader, ges, Pay{.preview = true});
    EXPECT_EQ(white.response.status(), Response_PayCost::FORCED);

    // The static covers only its controller's spells.
    Server_Player *q = players[1];
    Server_Card *giant = put(q, "Test Giant", ZoneNames::STACK);
    setPool(q, "g", 2);
    Paid theirs = pay(q, giant, ges);
    EXPECT_EQ(theirs.response.status(), Response_PayCost::FORCED);
}

TEST_F(StaticOptionalCostTest, StaticOnlyWorksOnTheBattlefield)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Defiler", ZoneNames::HAND);
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid paid = pay(p, giant, ges);
    EXPECT_EQ(paid.response.status(), Response_PayCost::FORCED);
}

TEST_F(StaticOptionalCostTest, OwnAdditionalCostKeepsAutoPayOffAndManualPaymentUndoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gainer = put(p, "Test Gainer", ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    Paid paid = pay(p, gainer, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_TRUE(paid.hasIssueContaining("Test Gainer"));
    EXPECT_EQ(pool(p, "g"), 1);
    // The payer paid the extra cost by hand and pays the {G} as chosen.
    Paid manual = pay(p, gainer, ges, Pay{.hasPayment = true, .g = 1});
    ASSERT_EQ(manual.code, Response::RespOk);
    EXPECT_TRUE(manual.response.paid());
    EXPECT_EQ(pool(p, "g"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 1);
    // A spell without an additional cost is still priced automatically.
    Server_Card *plain = put(p, "Test Plain", ZoneNames::STACK);
    EXPECT_EQ(pay(p, plain, ges).response.status(), Response_PayCost::FORCED);
}

TEST_F(StaticOptionalCostTest, OwnAdditionalCostWithoutEffectZoneKeepsAutoPayOff)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test NoZone", ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(StaticOptionalCostTest, ResolveAsksAndRunsTheGatedLinksByTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *paidSpell = put(p, "Test Gainer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, paidSpell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // "Was the additional cost paid?"
    EXPECT_EQ(p->getLifeTotal(), 40);              // nothing happens before the answer
    answer(p, 0);
    EXPECT_EQ(p->getLifeTotal(), 45); // +1 and the paid-only +4; the unpaid-only loss is skipped
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(paidSpell->getZone()->getName(), QString(ZoneNames::STACK));

    ASSERT_EQ(resolve(p, paidSpell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 1);
    EXPECT_EQ(p->getLifeTotal(), 39); // +1 and the unpaid-only -2
}

TEST_F(StaticOptionalCostTest, CancellingTheQuestionChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gainer = put(p, "Test Gainer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, gainer, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, -1);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(gainer->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(gainer->getOptionalCostPaid(), -1);
}

TEST_F(StaticOptionalCostTest, PaidCountInAnAmountIsReadFromTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *counted = put(p, "Test Counted", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, counted, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(p->getLifeTotal(), 45);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    ASSERT_EQ(resolve(p, counted, ges), Response::RespOk);
    answer(p, 1);
    EXPECT_EQ(p->getLifeTotal(), 42);
}

TEST_F(StaticOptionalCostTest, ASpellThatDoesNotReadTheAnswerIsNotAsked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *plain = put(p, "Test Plain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, plain, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 43);
}

} // namespace
