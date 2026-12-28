/** @file t8_378_amount_and_count_reader_announce_p2_test.cpp
 *  @brief PSEUDO-KICKER: "you may pay {cost} any number of times" (RaiseCost with Amount$ <Number$0 SVar> and
 *         Announce$) is an additional cost paid any number of times, not kicker (CR 702.33); the paid times are read
 *         by the effect. Scripts are made-up cards.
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
    {"taste", "Name:Test Taste\nManaCost:3 G\nTypes:Sorcery\n"
              "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ 1 G | Amount$ PseudoKicker | EffectZone$ "
              "All | Description$ As an additional cost to cast this spell, you may pay {1}{G} any number of times.\n"
              "A:SP$ GainLife | LifeAmount$ SVar$X/Times.3 | Announce$ PseudoKicker | SpellDescription$ You gain 3 "
              "life plus 3 for each additional.\n"
              "SVar:X:SVar$PseudoKicker/Plus.1\nSVar:PseudoKicker:Number$0\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Creature Lizard\nPT:1/1\n"
                "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidSA$ Spell.Kicked | TriggerZones$ Battlefield | Execute$ TrigGain | "
                "TriggerDescription$ Whenever you cast a kicked spell, you gain 1 life.\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"kicked", "Name:Test Kicked\nManaCost:G\nTypes:Sorcery\nK:Kicker:1 G\n"
               "A:SP$ GainLife | LifeAmount$ 1 | SpellDescription$ You gain 1 life.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Taste", "Test Taste", "Test Watcher", "Test Kicked"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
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
    int kicks = -1; ///< times kicked; negative sends none
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8378PseudoKickerTest : public ::testing::Test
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
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static bool hasOfferedTrigger(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return true;
            }
        }
        return false;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(T8378PseudoKickerTest, PaidTwiceChargesTheCostTwiceAndGainsMore)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Taste", p);
    setPool(p, "g", 8);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.kicks = 2});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(pool(p, "g"), 0) << "{3}{G} plus two {1}{G}";
    EXPECT_EQ(spell->getTimesCostRepeated(), 2);
    EXPECT_EQ(spell->getTimesKicked(), 0) << "not a kicked spell (CR 702.33)";
    EXPECT_EQ(paid.response.kicks_paid(), 2);
    const int life = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 9);
}

TEST_F(T8378PseudoKickerTest, NotPaidGainsTheBaseAmount)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Taste", p);
    setPool(p, "g", 8);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 0}).response.paid());
    EXPECT_EQ(pool(p, "g"), 4);
    const int life = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 3);
}

TEST_F(T8378PseudoKickerTest, UndoRefundsTheExtraPayments)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Taste", p);
    setPool(p, "g", 8);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 2}).response.paid());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 8);
    EXPECT_EQ(spell->getTimesCostRepeated(), -1);
    EXPECT_EQ(spell->getTimesKicked(), -1);
    GameEventStorage again;
    ASSERT_TRUE(pay(p, spell, again, Pay{.kicks = 0}).response.paid());
    EXPECT_EQ(spell->getTimesCostRepeated(), 0);
    EXPECT_EQ(pool(p, "g"), 4);
}

TEST_F(T8378PseudoKickerTest, ExtraPaymentDoesNotOfferAKickedSpellTrigger)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Watcher"), nullptr);
    CAST(spell, "Test Taste", p);
    setPool(p, "g", 8);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 1}).response.paid());
    EXPECT_FALSE(hasOfferedTrigger(p));
}

// Control for the test above: the same watcher does see a spell that really is kicked.
TEST_F(T8378PseudoKickerTest, KickedSpellOffersTheTrigger)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Watcher"), nullptr);
    CAST(spell, "Test Kicked", p);
    setPool(p, "g", 3);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges, Pay{.kicks = 1}).response.paid());
    EXPECT_TRUE(hasOfferedTrigger(p));
}

TEST_F(T8378PseudoKickerTest, WithoutACountThePaymentIsNotGuessed)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Taste", p);
    setPool(p, "g", 8);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges).response.paid());
    EXPECT_EQ(pool(p, "g"), 8);
    EXPECT_EQ(spell->getTimesCostRepeated(), -1);
}

TEST(T8378PseudoKickerParse, OnlyAFixedManaCostThatWorksEverywhereIsRewritten)
{
    const auto parsed = [](const char *cost, const char *effectZone) {
        const QString script =
            QStringLiteral("Name:Test Parse\nManaCost:G\nTypes:Sorcery\n"
                           "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ %1 | Amount$ N%2\n"
                           "A:SP$ GainLife | LifeAmount$ N | Announce$ N\nSVar:N:Number$0\n")
                .arg(QLatin1String(cost), QLatin1String(effectZone));
        return rules::CardScript::parse(script).faces.at(0);
    };
    const rules::CardFace good = parsed("1 G", " | EffectZone$ All");
    EXPECT_TRUE(good.keywords.contains(QStringLiteral("RepeatedCost:1 G")));
    EXPECT_TRUE(good.statics.isEmpty());
    for (const auto &[cost, zoneText] : {std::pair{"X", " | EffectZone$ All"}, std::pair{"0", " | EffectZone$ All"},
                                         std::pair{"PayLife<1>", " | EffectZone$ All"},
                                         std::pair{"1 G", " | EffectZone$ Battlefield"}, std::pair{"1 G", ""}}) {
        const rules::CardFace left = parsed(cost, zoneText);
        EXPECT_TRUE(left.keywords.isEmpty()) << cost << zoneText;
        EXPECT_EQ(left.statics.size(), 1) << cost << zoneText;
    }
}

} // namespace
