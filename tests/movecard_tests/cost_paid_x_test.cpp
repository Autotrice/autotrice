/** @file cost_paid_x_test.cpp
 *  @brief COST-PAID-LKI / X-PAID: every X-sized cost part records its X, and every card moved, tapped or exiled to
 *         pay a cost has its last-known facts recorded at the one payment point, so the resolve can read them.
 *         Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Brute\nPT:5/5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gem", "Name:Test Gem\nManaCost:3\nTypes:Artifact\n"},
    {"food", "Name:Test Food\nManaCost:0\nTypes:Artifact Food\n"},
    {"sacx", "Name:Test Sac X\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ Sac<X/Creature> | NumCards$ X\n"
             "SVar:X:Count$xPaid\n"},
    {"discx", "Name:Test Discard X\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | Cost$ Discard<X/Card> | NumCards$ X\n"
              "SVar:X:Count$xPaid\n"},
    {"exgravex", "Name:Test Exile Grave X\nManaCost:0\nTypes:Artifact\n"
                 "A:AB$ Draw | Cost$ ExileFromGrave<X/Card> | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"exbattlex", "Name:Test Exile Battle X\nManaCost:0\nTypes:Artifact\n"
                  "A:AB$ Draw | Cost$ Exile<X/Creature> | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"waxmane", "Name:Test Waxmane Baku\nManaCost:2 W\nTypes:Creature Spirit\nPT:2/2\n"
                "A:AB$ Tap | Cost$ 1 SubCounter<X/KI> | TargetMin$ X | TargetMax$ X | ValidTgts$ Creature | "
                "IsCurse$ True\nSVar:X:Count$xPaid\n"},
    {"apothecary", "Name:Test Apothecary White\nManaCost:3 W\nTypes:Creature Human Cleric\nPT:3/4\n"
                   "A:AB$ Token | Cost$ W T tapXType<X/Food> | TokenAmount$ X | TokenScript$ w_1_1_human | "
                   "TokenOwner$ You\nSVar:X:Count$xPaid\n"},
    {"brion", "Name:Test Brion Stoutarm\nManaCost:2 R W\nTypes:Creature Giant Warrior\nPT:4/4\n"
              "A:AB$ DealDamage | Cost$ R T Sac<1/Creature.Other/another creature> | ValidTgts$ Player | "
              "NumDmg$ X\nSVar:X:Sacrificed$CardPower\n"},
    {"paylifex", "Name:Test Pay Life X\nManaCost:0\nTypes:Artifact\n"
                 "A:AB$ LoseLife | Cost$ PayLife<X> | Defined$ Player.Opponent | LifeAmount$ X\n"
                 "SVar:X:Count$xPaid\n"},
    {"discardlki", "Name:Test Discard LKI\nManaCost:0\nTypes:Artifact\n"
                   "A:AB$ Draw | Cost$ Discard<1/Card> | NumCards$ X\nSVar:X:Discarded$CardManaCost\n"},
    {"exilelki", "Name:Test Exile LKI\nManaCost:0\nTypes:Artifact\n"
                 "A:AB$ Draw | Cost$ ExileFromGrave<1/Card> | NumCards$ X\nSVar:X:Exiled$CardManaCost\n"},
    {"xdiscardspell", "Name:Test X Discard Spell\nManaCost:1 B\nTypes:Sorcery\n"
                      "A:SP$ Draw | Cost$ X 1 B Discard<X/Card> | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"sacspell", "Name:Test Sac Spell\nManaCost:1 B\nTypes:Instant\n"
                 "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"manasac", "Name:Test Mana Sac Power\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T Sac<X/Creature> | Produced$ C | Amount$ X | SubAbility$ DBLose\n"
                "SVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ Y\n"
                "SVar:X:Count$xPaid\nSVar:Y:Sacrificed$CardPower\n"},
    {"quest", "Name:Test Quest\nManaCost:0\nTypes:Enchantment\n"
              "A:AB$ Draw | Cost$ SubCounter<5/QUEST> Sac<1/CARDNAME> | NumCards$ 1\n"},
    {"firestormx", "Name:Test Defined Discard X\nManaCost:R\nTypes:Instant\n"
                   "A:SP$ Draw | Cost$ R Discard<X/Card> | NumCards$ 1\nSVar:X:TargetedObjects$Amount\n"},
    {"araumix", "Name:Test Defined Exile Grave X\nManaCost:0\nTypes:Artifact\n"
                "A:AB$ Draw | Cost$ ExileFromGrave<X/Card> | NumCards$ 1\nSVar:X:PlayerCountOpponents$Amount\n"},
    {"nosvarx", "Name:Test No SVar Sac X\nManaCost:0\nTypes:Artifact\n"
                "A:AB$ Draw | Cost$ Sac<X/Creature> | NumCards$ 1\n"},
    {"plumb", "Name:Test Plumb\nManaCost:1 B\nTypes:Instant\n"
              "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | NumCards$ 1\nSVar:X:Count$xPaid\n"},
    {"waterbendx", "Name:Test Waterbend X\nManaCost:1 B B\nTypes:Sorcery\n"
                   "S:Mode$ RaiseCost | ValidCard$ Card.Self | Activator$ You | Type$ Spell | Cost$ Waterbend<X> | "
                   "EffectZone$ All | Description$ x\n"
                   "A:SP$ ChangeZone | Announce$ X | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature | "
                   "TargetMin$ X | TargetMax$ X | SubAbility$ DBClean\n"
                   "SVar:X:Count$xPaid\nSVar:DBClean:DB$ Cleanup\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sac X", "Test Discard X", "Test Exile Grave X", "Test Exile Battle X",
                             "Test Waxmane Baku", "Test Apothecary White", "Test Brion Stoutarm",
                             "Test Pay Life X", "Test Discard LKI", "Test Exile LKI", "Test X Discard Spell",
                             "Test Sac Spell", "Test Mana Sac Power", "Test Quest", "Test Defined Discard X",
                             "Test Defined Exile Grave X", "Test No SVar Sac X", "Test Plumb", "Test Waterbend X",
                             "Test Brute", "Test Bear", "Test Gem", "Test Food"}) {
        deck.addCard(name, "main");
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
    int x = -1;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
};

class CostPaidXTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_human",
                                      "Name:Human Token\nManaCost:no cost\nColors:white\nTypes:Creature Human\nPT:1/1\n");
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
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase, so sorcery-speed casts are allowed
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

    static Server_Card *activate(Server_Player *player, const Server_Card *source, int x, bool payCost,
                                 GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(payCost);
        if (x >= 0) {
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
        return notices.isEmpty() ? nullptr : zone(player, ZoneNames::STACK)->getCard(notices.first().card_id());
    }

    static Response::ResponseCode arrowToCard(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *activateAndPay(Server_Player *p, Server_Card *source, int x, const QList<Server_Card *> &picks,
                                GameEventStorage &activateEvents, GameEventStorage &payEvents,
                                GameEventStorage &answerEvents, bool payCostAtActivation = false)
    {
        Server_Card *token = activate(p, source, x, payCostAtActivation, activateEvents);
        if (!token) {
            return nullptr;
        }
        EXPECT_EQ(pay(p, token, payEvents, Pay{.x = x}).code, Response::RespOk);
        if (!picks.isEmpty() || game->getPendingResolve()) {
            if (!game->getPendingResolve()) {
                ADD_FAILURE() << "no pick prompt";
                return token;
            }
            QStringList keys;
            for (const Server_Card *pick : picks) {
                keys << QStringLiteral("c%1").arg(pick->getId());
            }
            EXPECT_EQ(p->answerAltCostPay(*game->getPendingResolve(), keys, answerEvents), Response::RespOk);
        }
        return token;
    }
};

TEST_F(CostPaidXTest, SacrificeXAnnouncedIsPaidCountedAndRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac X");
    Server_Card *a = put(p, "Test Bear");
    Server_Card *b = put(p, "Test Brute");
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, sac, 2, {a, b}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().contains(a), false);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().contains(b), false);
    ASSERT_TRUE(token->getPaidSacrificed().has_value());
    EXPECT_EQ(token->getPaidSacrificed()->size(), 2);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 2) << "Count$xPaid read the announced X";
}

TEST_F(CostPaidXTest, DiscardXAnnouncedIsPaidCountedAndRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *disc = put(p, "Test Discard X");
    Server_Card *a = put(p, "Test Gem", ZoneNames::HAND);
    Server_Card *b = put(p, "Test Bear", ZoneNames::HAND);
    const int before = handSize(p);
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, disc, 2, {a, b}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_EQ(handSize(p), before - 2);
    ASSERT_TRUE(token->getPaidDiscarded().has_value());
    EXPECT_EQ(token->getPaidDiscarded()->size(), 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before) << "Count$xPaid read 2 draws after discarding 2";
}

TEST_F(CostPaidXTest, ExileFromGraveXAnnouncedIsPaidCountedAndRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ex = put(p, "Test Exile Grave X");
    Server_Card *a = put(p, "Test Gem", ZoneNames::GRAVE);
    Server_Card *b = put(p, "Test Bear", ZoneNames::GRAVE);
    const int before = handSize(p);
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, ex, 2, {a, b}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
    ASSERT_TRUE(token->getPaidExiled().has_value());
    EXPECT_EQ(token->getPaidExiled()->size(), 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 2);
}

TEST_F(CostPaidXTest, ExileFromBattlefieldXAnnouncedIsPaidCountedAndRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ex = put(p, "Test Exile Battle X");
    Server_Card *a = put(p, "Test Bear");
    Server_Card *b = put(p, "Test Brute");
    const int before = handSize(p);
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, ex, 2, {a, b}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(a));
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(b));
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
    ASSERT_TRUE(token->getPaidExiled().has_value());
    EXPECT_EQ(token->getPaidExiled()->size(), 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 2);
}

TEST_F(CostPaidXTest, WaxmaneBakuRemovesXKiCountersAndTapsXTargets)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *baku = put(p, "Test Waxmane Baku");
    ASSERT_TRUE(baku->setCounterByType(QStringLiteral("KI"), 3));
    Server_Card *t1 = put(players[1], "Test Bear");
    Server_Card *t2 = put(players[1], "Test Bear");
    setPool(p, "g", 1);
    GameEventStorage ges;
    Server_Card *token = activate(p, baku, 2, true, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_EQ(baku->getCounter(baku->counterIdForType(QStringLiteral("KI"))), 1);
    ASSERT_EQ(arrowToCard(p, token, t1), Response::RespOk);
    ASSERT_EQ(arrowToCard(p, token, t2), Response::RespOk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_TRUE(t1->getTapped());
    EXPECT_TRUE(t2->getTapped());
}

TEST_F(CostPaidXTest, WaxmaneBakuRefusesXAboveItsCounters)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *baku = put(p, "Test Waxmane Baku");
    ASSERT_TRUE(baku->setCounterByType(QStringLiteral("KI"), 2));
    setPool(p, "g", 2);
    GameEventStorage ges;
    Server_Card *token = activate(p, baku, 3, true, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), -1);
    EXPECT_EQ(baku->getCounter(baku->counterIdForType(QStringLiteral("KI"))), 2);
}

TEST_F(CostPaidXTest, ApothecaryWhiteTapsXFoodAndMakesXTokens)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *white = put(p, "Test Apothecary White");
    white->setSummoningSick(false);
    Server_Card *f1 = put(p, "Test Food");
    Server_Card *f2 = put(p, "Test Food");
    setPool(p, "w", 1);
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, white, 2, {f1, f2}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_TRUE(f1->getTapped());
    EXPECT_TRUE(f2->getTapped());
    ASSERT_TRUE(token->getPaidTapped().has_value());
    EXPECT_EQ(token->getPaidTapped()->size(), 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    int humans = 0;
    for (const Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
        humans += card->getName() == QLatin1String("Human Token");
    }
    EXPECT_EQ(humans, 2) << "Apothecary White made X 1/1 Humans";
}

TEST_F(CostPaidXTest, RaiseCostWaterbendXRecordsThePaidXAndItsTargetMax)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Waterbend X", ZoneNames::STACK);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(spell && bear);
    setPool(p, "b", 4);
    GameEventStorage payEvents;
    const Paid paid = pay(p, spell, payEvents, Pay{.x = 1, .hasPayment = true, .b = 4});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid()) << paid.response.issues(0);
    EXPECT_EQ(spell->getXPaid(), 1);
    ASSERT_EQ(arrowToCard(p, spell, bear), Response::RespOk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE)) << "TargetMax$ X read the paid X = 1";
}

TEST_F(CostPaidXTest, PayLifeXSetsXAndReadsItAtResolve)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *src = put(p, "Test Pay Life X");
    const int beforeLife = life(p);
    const int beforeOpp = life(players[1]);
    GameEventStorage ges;
    Server_Card *token = activate(p, src, 2, true, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 2);
    EXPECT_EQ(life(p), beforeLife - 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(players[1]), beforeOpp - 2);
}

TEST_F(CostPaidXTest, BrionStoutarmSacrificingAFivePowerCreatureDealsFive)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *brion = put(p, "Test Brion Stoutarm");
    brion->setSummoningSick(false);
    Server_Card *brute = put(p, "Test Brute");
    setPool(p, "r", 1);
    GameEventStorage actEvents;
    Server_Card *token = activate(p, brion, -1, false, actEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(brute->getId())},
                                  answerEvents),
              Response::RespOk);
    ASSERT_TRUE(token->getPaidSacrificed().has_value());
    EXPECT_EQ(token->getPaidSacrificed()->first().power, 5);
    ASSERT_EQ(arrowToPlayer(p, token, players[1]), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 5) << "NumDmg$ X read Sacrificed$CardPower";
}

TEST_F(CostPaidXTest, DiscardedAndExiledAmountsReadThePaidCardAsItLastWas)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *disc = put(p, "Test Discard LKI");
    Server_Card *gem = put(p, "Test Gem", ZoneNames::HAND);
    GameEventStorage actEvents;
    Server_Card *token = activate(p, disc, -1, false, actEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(gem->getId())},
                                  answerEvents),
              Response::RespOk);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3) << "Discarded$CardManaCost read the Gem's mana value";

    Server_Card *exile = put(p, "Test Exile LKI");
    Server_Card *exiledCard = put(p, "Test Gem", ZoneNames::GRAVE);
    GameEventStorage actEvents2;
    Server_Card *token2 = activate(p, exile, -1, false, actEvents2);
    ASSERT_NE(token2, nullptr);
    GameEventStorage payEvents2;
    ASSERT_EQ(pay(p, token2, payEvents2).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents2;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(exiledCard->getId())},
                                  answerEvents2),
              Response::RespOk);
    const int before2 = handSize(p);
    GameEventStorage resolveEvents2;
    ASSERT_EQ(resolve(p, token2, resolveEvents2), Response::RespOk);
    EXPECT_EQ(handSize(p), before2 + 3) << "Exiled$CardManaCost read the exiled card's mana value";
}

TEST_F(CostPaidXTest, NonSacrificeXPartWithoutAnnouncedXAsksForIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *disc = put(p, "Test Discard X");
    GameEventStorage actEvents;
    Server_Card *token = activate(p, disc, -1, false, actEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    Paid paid = pay(p, token, payEvents);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("the cost has X"));
    EXPECT_EQ(token->getXPaid(), -1);
}

TEST_F(CostPaidXTest, ManaXAndDiscardXShareTheAnnouncedX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test X Discard Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *a = put(p, "Test Gem", ZoneNames::HAND);
    Server_Card *b = put(p, "Test Bear", ZoneNames::HAND);
    setPool(p, "b", 2);
    setPool(p, "g", 2);
    const int before = handSize(p);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, spell, payEvents, Pay{.x = 2}).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(),
                                  {QStringLiteral("c%1").arg(a->getId()), QStringLiteral("c%1").arg(b->getId())},
                                  answerEvents),
              Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), 2);
    EXPECT_EQ(handSize(p), before - 2);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before) << "drew X cards after discarding X";
}

TEST_F(CostPaidXTest, UnGatedSacrificeXSpellStillCountsTheCardsSacrificed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Sac Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(brute, nullptr);
    setPool(p, "b", 1);
    setPool(p, "g", 1);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, spell, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(brute->getId())},
                                  answerEvents),
              Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), 1);
    ASSERT_TRUE(spell->getPaidSacrificed().has_value());
    EXPECT_EQ(spell->getPaidSacrificed()->first().power, 5);
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 1);
}

TEST_F(CostPaidXTest, ZeroXNeedsNoCardsAndRecordsZero)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *disc = put(p, "Test Discard X");
    GameEventStorage actEvents;
    Server_Card *token = activate(p, disc, 0, true, actEvents);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getXPaid(), 0);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty()) << "nothing discarded for X = 0";
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before);
}

TEST_F(CostPaidXTest, ManaAbilitySacrificeXRecordsXAndTheSacrificedCardsFacts)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *src = put(p, "Test Mana Sac Power");
    Server_Card *a = put(p, "Test Bear");
    Server_Card *b = put(p, "Test Brute");
    Command_TapForMana cmd;
    cmd.set_card_id(src->getId());
    cmd.set_ability_index(0);
    cmd.add_choice(QString::number(a->getId()).toStdString());
    cmd.add_choice(QString::number(b->getId()).toStdString());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdTapForMana(cmd, rc, ges), Response::RespOk);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(a));
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(b));
    EXPECT_EQ(life(players[1]), 40 - 7) << "Count$xPaid 2 and Sacrificed$CardPower 2 + 5";
}

TEST_F(CostPaidXTest, UndoClearsXAndRestoresThePaidCards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac X");
    Server_Card *a = put(p, "Test Bear");
    Server_Card *b = put(p, "Test Brute");
    GameEventStorage ges1, ges2, ges3;
    Server_Card *token = activateAndPay(p, sac, 2, {a, b}, ges1, ges2, ges3);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(token->getXPaid(), 2);
    ASSERT_FALSE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(token->getXPaid(), -1);
    EXPECT_FALSE(token->getPaidSacrificed().has_value());
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(a));
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(b));
}

TEST_F(CostPaidXTest, UndoRestoresQuestCountersRemovedToSacrificeItself)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *quest = put(p, "Test Quest");
    ASSERT_NE(quest, nullptr);
    const int questCounter = quest->counterIdForType(QStringLiteral("QUEST"));
    ASSERT_TRUE(quest->setCounterByType(QStringLiteral("QUEST"), 5));
    GameEventStorage ges;
    Server_Card *token = activate(p, quest, -1, true, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(quest));
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().contains(quest));
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    Server_Card *restored = zone(p, ZoneNames::TABLE)->getCard(quest->getId());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->getCounter(questCounter), 5) << "undo puts back the five quest counters as well as the card";
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(CostPaidXTest, CardDefinedDiscardXIsNotPaidWithZeroDiscards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Defined Discard X", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *gem = put(p, "Test Gem", ZoneNames::HAND);
    ASSERT_NE(gem, nullptr);
    setPool(p, "r", 1);
    GameEventStorage payEvents;
    Paid paid = pay(p, spell, payEvents, Pay{.x = 0});
    EXPECT_FALSE(paid.response.paid()) << "the card's own X is not the payer's announced X";
    EXPECT_TRUE(zone(p, ZoneNames::HAND)->getCards().contains(gem));
    EXPECT_EQ(spell->getXPaid(), -1);
    EXPECT_EQ(counter(p, "r")->getCount(), 1);
}

TEST_F(CostPaidXTest, CardDefinedExileXIsNotPaidWithZeroExiles)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *src = put(p, "Test Defined Exile Grave X");
    ASSERT_NE(src, nullptr);
    Server_Card *gem = put(p, "Test Gem", ZoneNames::GRAVE);
    ASSERT_NE(gem, nullptr);
    GameEventStorage actEvents;
    Server_Card *token = activate(p, src, -1, false, actEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    Paid paid = pay(p, token, payEvents, Pay{.x = 0});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(token->getXPaid(), -1);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().contains(gem));
    EXPECT_FALSE(zone(p, ZoneNames::EXILE)->getCards().contains(gem));
}

TEST_F(CostPaidXTest, XWithoutAnSVarIsStillAnnouncedByThePayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *src = put(p, "Test No SVar Sac X");
    ASSERT_NE(src, nullptr);
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    GameEventStorage actEvents;
    Server_Card *token = activate(p, src, -1, false, actEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents, Pay{.x = 1}).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(bear->getId())},
                                  answerEvents),
              Response::RespOk);
    EXPECT_EQ(token->getXPaid(), 1);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(bear));
}

TEST_F(CostPaidXTest, ChosenManaPaymentStillAsksForTheSacrificeX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plumb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *a = put(p, "Test Bear");
    Server_Card *b = put(p, "Test Bear");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    setPool(p, "b", 1);
    setPool(p, "g", 1);
    setPool(p, "w", 1);
    GameEventStorage payEvents;
    Paid paid = pay(p, spell, payEvents, Pay{.hasPayment = true, .w = 1, .b = 1});
    EXPECT_FALSE(paid.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a chosen mana payment doesn't answer the sacrifice X";
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(),
                                  {QStringLiteral("c%1").arg(a->getId()), QStringLiteral("c%1").arg(b->getId())},
                                  answerEvents),
              Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), 2);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(a));
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(b));
    ASSERT_TRUE(spell->getPaidSacrificed().has_value());
    EXPECT_EQ(spell->getPaidSacrificed()->size(), 2);
}

} // namespace
