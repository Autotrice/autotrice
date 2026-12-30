/** @file pay_cost_test.cpp
 *  @brief Tests for Command_PayCost and CostPayer (docs/forge-rules.md, "Mana and costs"): paying a spell's
 *         cost from the six pool counters with the rules payment planner. Advisory: a chosen payment is made
 *         even when it doesn't match, a shortfall is an issue, and taps plus payment undo as one step.
 *         Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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
    {"tower", "Name:Test Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"charm", "Name:Test Charm\nManaCost:1 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"giant", "Name:Test Giant\nManaCost:G G\nTypes:Creature Giant\nPT:4/4\n"},
    {"leader", "Name:Test Leader\nManaCost:1 W U\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"fireball", "Name:Test Fireball\nManaCost:X R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                 "SVar:X:Count$xPaid\n"},
    {"pact", "Name:Test Pact\nManaCost:B\nTypes:Sorcery\nA:SP$ Draw | Cost$ B PayLife<2> | NumCards$ 2\n"},
    {"reducer", "Name:Test Reducer\nManaCost:1\nTypes:Artifact\n"
                "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"taxer", "Name:Test Taxer\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Opponent | Amount$ 1\n"},
    {"grump", "Name:Test Grump\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Amount$ 1 | Condition$ TestNeverSupported\n"},
    {"lotus", "Name:Test Lotus\nTypes:Artifact\nA:AB$ Mana | Cost$ T Exile<1/CARDNAME> | Produced$ G | Amount$ 3\n"},
    {"returner",
     "Name:Test Returner\nTypes:Creature Beast\nPT:1/1\nA:AB$ Mana | Cost$ T Return<1/CARDNAME> | Produced$ R\n"},
    {"cheapie", "Name:Test Cheapie\nManaCost:2 U\nTypes:Sorcery\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | EffectZone$ All\n"
                "A:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ox", "Name:Test Ox\nManaCost:1 G\nTypes:Creature Ox\nPT:2/2\n"},
    {"pit", "Name:Test Pit\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ ExileFromHand<1/Card> | NumCards$ 1\n"},
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ tapXType<2/Creature> | NumCards$ 1\n"},
    {"phyrex", "Name:Test Phyrex\nManaCost:WP\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"snowy", "Name:Test Snowy\nManaCost:S\nTypes:Snow Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name :
         {"Test Tower", "Test Bolt", "Test Charm", "Test Giant", "Test Leader", "Test Fireball", "Test Pact",
          "Test Reducer", "Test Taxer", "Test Grump", "Test Cheapie", "Test Lotus", "Test Returner", "Test Bear",
          "Test Ox", "Test Pit", "Test Tapper", "Test Phyrex", "Test Snowy"}) {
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
    bool hasLife = false; ///< send `life` with the payment (a Phyrexian shard paid with life)
    int life = 0;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class PayCostTest : public ::testing::Test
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to, bool cast = false)
    {
        if (cast) {
            Command_MoveCard cmd;
            cmd.set_start_player_id(player->getPlayerId());
            cmd.set_start_zone(from);
            cmd.set_target_player_id(player->getPlayerId());
            cmd.set_target_zone(to);
            cmd.set_x(-1);
            cmd.set_y(0);
            cmd.set_intent(Command_MoveCard::INTENT_CAST);
            cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(player->cmdMoveCard(cmd, rc, ges), Response::RespOk);
            return;
        }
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
        }
        if (p.hasLife) {
            cmd.set_life(p.life);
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

    static Response::ResponseCode tapMana(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card with its cost, returning the ability token on the stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// Answers the open cost prompt with @p indexes.
    void answer(Server_Player *player, const QList<int> &indexes)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (const int index : indexes) {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(PayCostTest, ForcedPaymentIsMadeAndUndoneAsOneStep)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    setPool(p, "r", 2);

    GameEventStorage preview;
    Paid planned = pay(p, bolt, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    ASSERT_TRUE(planned.hasResponse);
    EXPECT_EQ(planned.response.status(), Response_PayCost::FORCED);
    EXPECT_FALSE(planned.response.paid());
    EXPECT_EQ(planned.response.spend().r(), 1);
    EXPECT_EQ(planned.response.cost(), "R");
    EXPECT_EQ(pool(p, "r"), 2) << "a preview changes nothing";
    EXPECT_TRUE(noticesOf(preview, Event_GameLogNotice::COST_PAID).isEmpty());

    GameEventStorage ges;
    Paid paid = pay(p, bolt, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "r"), 1);
    const auto notices = noticesOf(ges, Event_GameLogNotice::COST_PAID);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_name(), "Test Bolt");
    EXPECT_EQ(notices.first().value(), 1);

    GameEventStorage again;
    Paid twice = pay(p, bolt, again, Pay{.preview = true});
    EXPECT_TRUE(twice.hasIssueContaining("already paid"));

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 2);
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::MANA_UNDONE).size(), 1);
}

TEST_F(PayCostTest, TwoWaysToPayAsksAndAChosenPaymentIsMade)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    setPool(p, "w", 1);
    setPool(p, "u", 1);
    setPool(p, "g", 1);

    GameEventStorage ges;
    Paid asked = pay(p, charm, ges);
    ASSERT_EQ(asked.code, Response::RespOk);
    EXPECT_EQ(asked.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_FALSE(asked.response.paid());
    EXPECT_EQ(pool(p, "w") + pool(p, "u") + pool(p, "g"), 3);

    Paid chosen = pay(p, charm, ges, Pay{.hasPayment = true, .w = 1, .g = 1});
    ASSERT_EQ(chosen.code, Response::RespOk);
    EXPECT_TRUE(chosen.response.paid());
    EXPECT_EQ(chosen.response.issues_size(), 0);
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "u"), 1);
}

TEST_F(PayCostTest, ShortfallIsAnIssueAndAManualUnderpaymentStillGoesThrough)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    setPool(p, "w", 1);

    GameEventStorage ges;
    Paid short1 = pay(p, charm, ges);
    ASSERT_EQ(short1.code, Response::RespOk);
    EXPECT_EQ(short1.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(short1.response.shortfall(), 1);
    EXPECT_TRUE(short1.hasIssueContaining("short"));
    EXPECT_EQ(pool(p, "w"), 1);

    Paid manual = pay(p, charm, ges, Pay{.hasPayment = true, .w = 1});
    ASSERT_EQ(manual.code, Response::RespOk);
    EXPECT_TRUE(manual.response.paid());
    EXPECT_TRUE(manual.hasIssueContaining("underpaid"));
    EXPECT_EQ(pool(p, "w"), 0);
}

TEST_F(PayCostTest, SpendingMoreThanThePoolHoldsChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    Paid paid = pay(p, bolt, ges, Pay{.hasPayment = true, .r = 2});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COST_PAID).isEmpty());
}

TEST_F(PayCostTest, ChosenSourcesAreTappedAndUntappedWithThePayment)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *f1 = put(p, "Forest");
    Server_Card *f2 = put(p, "Forest");
    Server_Card *tower = put(p, "Test Tower");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    ASSERT_TRUE(f1 && f2 && tower && giant);

    GameEventStorage ges;
    Paid preview = pay(p, giant, ges, Pay{.preview = true});
    EXPECT_EQ(preview.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(preview.response.shortfall(), 2);
    EXPECT_EQ(preview.response.sources_size(), 3) << "two forests and the tower";
    bool towerChooses = false;
    for (const auto &source : preview.response.sources()) {
        if (source.card_id() == tower->getId()) {
            towerChooses = source.choose() && source.produces() == "WU";
        }
    }
    EXPECT_TRUE(towerChooses);

    Paid paid = pay(p, giant, ges, Pay{.sources = {f1->getId(), f2->getId()}});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::FORCED);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(f1->getTapped());
    EXPECT_TRUE(f2->getTapped());
    EXPECT_FALSE(tower->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_FALSE(f1->getTapped());
    EXPECT_FALSE(f2->getTapped());
    EXPECT_EQ(pool(p, "g"), 0) << "the taps and the payment cancel out";
}

TEST_F(PayCostTest, AFailingSourceRefusesTheWholeRequest)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *f1 = put(p, "Forest");
    Server_Card *tower = put(p, "Test Tower");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);

    GameEventStorage ges;
    // The tower needs a colour choice: nothing is tapped, not even the forest listed before it.
    Paid paid = pay(p, giant, ges, Pay{.sources = {f1->getId(), tower->getId()}});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(f1->getTapped());
    EXPECT_FALSE(tower->getTapped());
    EXPECT_TRUE(paid.hasIssueContaining("choose"));
}

TEST_F(PayCostTest, UndoIsRefusedOnceTheSpellLeftTheStack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, bolt, ges).response.paid());
    move(p, bolt, ZoneNames::STACK, ZoneNames::GRAVE);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespContextError);
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::UNDO_MANA_FAILED).size(), 1);
    EXPECT_EQ(pool(p, "r"), 0);
}

TEST_F(PayCostTest, LifeIsPaidAndRefundedOnUndo)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *pact = put(p, "Test Pact", ZoneNames::STACK);
    setPool(p, "b", 1);
    GameEventStorage ges;
    Paid paid = pay(p, pact, ges);
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.life(), 2);
    EXPECT_EQ(p->getLifeTotal(), 38);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(pool(p, "b"), 1);
}

TEST_F(PayCostTest, UnsupportedCostIsPaidByHandWithAnIssue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fireball = put(p, "Test Fireball", ZoneNames::STACK);
    setPool(p, "r", 4);
    GameEventStorage ges;
    Paid auto1 = pay(p, fireball, ges);
    EXPECT_EQ(auto1.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(auto1.response.paid());
    EXPECT_EQ(pool(p, "r"), 4);

    Paid manual = pay(p, fireball, ges, Pay{.hasPayment = true, .r = 4});
    ASSERT_EQ(manual.code, Response::RespOk);
    EXPECT_TRUE(manual.response.paid());
    EXPECT_TRUE(manual.hasIssueContaining("can't check"));
    EXPECT_EQ(pool(p, "r"), 0);
}

TEST_F(PayCostTest, ConditionalCostStaticTurnsOffAutoPay)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Grump");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    Paid paid = pay(p, bolt, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(paid.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_TRUE(paid.hasIssueContaining("Test Grump"));
    EXPECT_EQ(pool(p, "r"), 1);
}

TEST_F(PayCostTest, PlainReductionShowsTheAdjustedCostAndPaysIt)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Reducer");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    setPool(p, "w", 2);

    GameEventStorage preview;
    Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.status(), Response_PayCost::FORCED);
    EXPECT_EQ(planned.response.cost(), "W");
    EXPECT_EQ(planned.response.base_cost(), "1 W");
    ASSERT_EQ(planned.response.adjustments_size(), 1);
    EXPECT_EQ(planned.response.adjustments(0).card_name(), "Test Reducer");
    EXPECT_FALSE(planned.response.adjustments(0).raise());
    EXPECT_EQ(pool(p, "w"), 2);

    GameEventStorage ges;
    Paid paid = pay(p, charm, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "w"), 1);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "w"), 2);
}

TEST_F(PayCostTest, ModifiersThatDoNotApplyChangeNothingAndDoNotVeto)
{
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Reducer"); // Activator$ You: not for the opponent
    put(p, "Test Reducer");          // ValidCard$ Instant: not for a creature
    Server_Card *giant = put(p, "Test Giant", ZoneNames::STACK);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid paid = pay(p, giant, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(paid.response.status(), Response_PayCost::FORCED);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "G G");
    EXPECT_EQ(paid.response.adjustments_size(), 0);
    EXPECT_FALSE(paid.response.has_base_cost());

    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    setPool(p, "w", 2);
    Paid preview = pay(p, charm, ges, Pay{.preview = true});
    EXPECT_EQ(preview.response.cost(), "W") << "only the caster's own reducer applies";
    EXPECT_EQ(preview.response.adjustments_size(), 1);
}

TEST_F(PayCostTest, OpponentsRaiseIsAppliedAndNamed)
{
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Taxer");
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    setPool(p, "r", 2);
    GameEventStorage ges;
    Paid planned = pay(p, bolt, ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.status(), Response_PayCost::FORCED);
    EXPECT_EQ(planned.response.cost(), "1 R");
    EXPECT_EQ(planned.response.base_cost(), "R");
    ASSERT_EQ(planned.response.adjustments_size(), 1);
    EXPECT_TRUE(planned.response.adjustments(0).raise());

    put(p, "Test Taxer"); // the caster's own does not raise their spells
    Paid again = pay(p, bolt, ges, Pay{.preview = true});
    EXPECT_EQ(again.response.cost(), "1 R");
}

TEST_F(PayCostTest, ASpellsOwnReductionApplies)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cheapie = put(p, "Test Cheapie", ZoneNames::STACK);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    Paid planned = pay(p, cheapie, ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "1 U");
    EXPECT_EQ(planned.response.base_cost(), "2 U");
    ASSERT_EQ(planned.response.adjustments_size(), 1);
    EXPECT_EQ(planned.response.adjustments(0).card_name(), "Test Cheapie");
}

TEST_F(PayCostTest, ACasterCanStillPayAnyAmountByHandWithAModifierOut)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Reducer");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    setPool(p, "w", 3);
    GameEventStorage ges;
    Paid paid = pay(p, charm, ges, Pay{.hasPayment = true, .w = 3});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_FALSE(paid.response.issues().empty()) << "the mismatch is advisory";
}

TEST_F(PayCostTest, CommanderTaxComesFromCastInfo)
{
    startGame(/*commander=*/true);
    Server_Player *p = players[0];
    Server_CardZone *command = zone(p, ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    ASSERT_EQ(command->getCards().size(), 1);
    Server_Card *leader = command->getCards().first();

    // First cast: no tax owed (the counter goes to 2 after the move).
    move(p, leader, ZoneNames::COMMAND, ZoneNames::STACK, /*cast=*/true);
    GameEventStorage ges;
    Paid first = pay(p, leader, ges, Pay{.preview = true});
    EXPECT_EQ(first.response.commander_tax(), 0);

    // Second cast: 2 owed, added as generic.
    move(p, leader, ZoneNames::STACK, ZoneNames::COMMAND);
    move(p, leader, ZoneNames::COMMAND, ZoneNames::STACK, /*cast=*/true);
    setPool(p, "w", 1);
    setPool(p, "u", 1);
    setPool(p, "g", 3);
    Paid second = pay(p, leader, ges);
    EXPECT_EQ(second.response.commander_tax(), 2);
    EXPECT_EQ(second.response.status(), Response_PayCost::FORCED);
    EXPECT_TRUE(second.response.paid());
    EXPECT_EQ(pool(p, "g"), 0);

    // Cast from hand (not the command zone): no tax.
    move(p, leader, ZoneNames::STACK, ZoneNames::HAND);
    move(p, leader, ZoneNames::HAND, ZoneNames::STACK, /*cast=*/true);
    Paid fromHand = pay(p, leader, ges, Pay{.preview = true});
    EXPECT_EQ(fromHand.response.commander_tax(), 0);
}

TEST_F(PayCostTest, OnlyCardsOnTheSendersStackAndOnlyWithAutomation)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(pay(players[1], bolt, ges).code, Response::RespNameNotFound);
    Server_Card *giant = put(p, "Test Giant");
    EXPECT_EQ(pay(p, giant, ges).code, Response::RespNameNotFound);
}

TEST_F(PayCostTest, PreviewFromHandAndCommandAppliesModifiersAndTaxWithoutMutating)
{
    startGame(/*commander=*/true);
    Server_Player *p = players[0];
    put(p, "Test Reducer");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::HAND);
    Server_Card *fireball = put(p, "Test Fireball", ZoneNames::HAND);
    ASSERT_TRUE(charm && fireball);
    setPool(p, "w", 1);
    setPool(p, "r", 1);

    // Non-preview from hand is refused.
    {
        Command_PayCost bad;
        bad.set_card_id(charm->getId());
        bad.set_zone(ZoneNames::HAND);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdPayCost(bad, rc, ges), Response::RespInvalidCommand);
    }

    // Preview instant in hand sees Test Reducer ({1}{W} -> {W}) without moving or draining pool.
    {
        Command_PayCost cmd;
        cmd.set_card_id(charm->getId());
        cmd.set_zone(ZoneNames::HAND);
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_FALSE(re->paid());
        EXPECT_EQ(re->cost(), "W");
        EXPECT_EQ(re->base_cost(), "1 W");
        ASSERT_EQ(re->adjustments_size(), 1);
        EXPECT_EQ(re->adjustments(0).card_name(), "Test Reducer");
        EXPECT_EQ(pool(p, "w"), 1);
        EXPECT_EQ(charm->getZone()->getName(), ZoneNames::HAND);
        EXPECT_TRUE(ges.getGameEventList().isEmpty());
    }

    // Preview X spell in hand prices X cleanly without setting xPaid on the card.
    {
        Command_PayCost cmd;
        cmd.set_card_id(fireball->getId());
        cmd.set_zone(ZoneNames::HAND);
        cmd.set_preview(true);
        cmd.set_x(3);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->cost(), "3 R");
        EXPECT_EQ(re->x_paid(), 3);
        EXPECT_EQ(fireball->getXPaid(), -1);
    }

    // Preview commander in command zone reads existing commander tax counter.
    Server_Card *leader = zone(p, ZoneNames::COMMAND)->getCards().first();
    ASSERT_NE(leader, nullptr);
    move(p, leader, ZoneNames::COMMAND, ZoneNames::STACK, /*cast=*/true);
    move(p, leader, ZoneNames::STACK, ZoneNames::COMMAND);
    {
        Command_PayCost cmd;
        cmd.set_card_id(leader->getId());
        cmd.set_zone(ZoneNames::COMMAND);
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->commander_tax(), 2);
        EXPECT_EQ(re->cost(), "1 W U 2");
    }
}

TEST_F(PayCostTest, RefusedWithoutAutomation)
{
    startGame(false, /*automate=*/false);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(pay(players[0], bolt, ges).code, Response::RespFunctionNotAllowed);
}

// MANA-COST-PICK on an activated ability: `ExileFromHand<1/Card>` asks which card, exiles it, and undo returns it.
TEST_F(PayCostTest, ExileFromHandAsAnAbilityCostAsksAndUndoReturnsTheCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *pit = put(p, "Test Pit");
    Server_Card *giant = put(p, "Test Giant", ZoneNames::HAND);
    ASSERT_TRUE(pit && giant);
    GameEventStorage activateGes;
    Server_Card *token = activate(p, pit, 0, activateGes);
    ASSERT_NE(token, nullptr);

    GameEventStorage payGes;
    const Paid asked = pay(p, token, payGes);
    ASSERT_TRUE(asked.hasResponse);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_TRUE(prompt->spec.text.contains("exile")) << prompt->spec.text.toStdString();
    ASSERT_EQ(prompt->spec.options.size(), 1) << "the only card in hand";
    EXPECT_EQ(prompt->spec.options.first().cardId, giant->getId());
    EXPECT_EQ(prompt->spec.options.first().zoneName, ZoneNames::HAND);
    answer(p, {0});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(giant->getId()), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCard(giant->getId()), nullptr);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(giant->getId()), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(giant->getId()), nullptr);
}

// MANA-COST-PICK on an activated ability: `tapXType<2/Creature>` asks for two permanents, taps them, and undo untaps.
TEST_F(PayCostTest, TapXTypeTwoAsAnAbilityCostAsksForTwoAndUndoUntapsThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *ox = put(p, "Test Ox");
    ASSERT_TRUE(tapper && bear && ox);
    GameEventStorage activateGes;
    Server_Card *token = activate(p, tapper, 0, activateGes);
    ASSERT_NE(token, nullptr);

    GameEventStorage payGes;
    pay(p, token, payGes);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 2) << "the two untapped creatures";
    answer(p, {0, 1});
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(ox->getTapped());

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(ox->getTapped());
}

// Phyrexian: the shard is paid with its colour or two life; the caster picks, and undo gives either back.
TEST_F(PayCostTest, PhyrexianShardIsPaidWithManaOrTwoLifeAndUndone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *phyrex = put(p, "Test Phyrex", ZoneNames::STACK);
    setPool(p, "w", 1);
    GameEventStorage ges;
    Paid withMana = pay(p, phyrex, ges, Pay{.hasPayment = true, .w = 1});
    ASSERT_TRUE(withMana.response.paid());
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(p->getLifeTotal(), 40);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "w"), 1);
    EXPECT_EQ(p->getLifeTotal(), 40);

    // No white mana: the caster sends the two life payment instead.
    setPool(p, "w", 0);
    GameEventStorage lifeGes;
    Paid withLife = pay(p, phyrex, lifeGes, Pay{.hasPayment = true, .hasLife = true, .life = 2});
    ASSERT_TRUE(withLife.response.paid());
    EXPECT_EQ(p->getLifeTotal(), 38);
    GameEventStorage lifeUndo;
    ASSERT_EQ(undoMana(p, lifeUndo), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

// Snow: {S} is paid with any mana, and the plan says the source must be snow (the pool does not know its source).
TEST_F(PayCostTest, SnowShardTakesAnyManaAndSaysItMustComeFromASnowSource)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *snowy = put(p, "Test Snowy", ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    const Paid paid = pay(p, snowy, ges);
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_TRUE(paid.hasIssueContaining("snow"));
}

} // namespace

TEST_F(PayCostTest, ExileOfTheSourceIsPaidWithTheTapAndUndone)
{
    startGame();
    Server_Card *lotus = put(players[0], "Test Lotus");
    const int exiled = zone(players[0], ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(tapMana(players[0], lotus, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exiled + 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty()) << "exiled, not sacrificed";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exiled);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().first()->getTapped());
}

TEST_F(PayCostTest, ReturnOfTheSourceGoesToHandAndUndoPutsItBack)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Returner");
    beast->setSummoningSick(false);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(tapMana(players[0], beast, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}
