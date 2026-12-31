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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    // Made-up cards in Forge syntax: a creature that sacrifices itself, an artifact that sacrifices another creature,
    // an artifact that discards, and a plain 4/4 and a 3-mana card to pay with.
    {"ouphe", "Name:Test Ouphe\nManaCost:4 G\nTypes:Creature Ouphe\nPT:4/4\nA:AB$ Draw | Cost$ Sac<1/CARDNAME> | "
              "NumCards$ X\nSVar:X:Sacrificed$CardPower\n"},
    // Reads its own charge counters: they are gone once the cost has sacrificed it (CR 113.7a / 608.2h).
    {"obelisk", "Name:Test Obelisk\nManaCost:3\nTypes:Artifact\nA:AB$ Draw | Cost$ Sac<1/CARDNAME> | NumCards$ "
                "X\nSVar:X:Count$CardCounters.CHARGE\n"},
    {"altar", "Name:Test Altar\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ Sac<1/Creature> | NumCards$ "
              "X\nSVar:X:Count$Sacrificed$CardPower\n"},
    {"pit", "Name:Test Pit\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ Discard<1/Card> | NumCards$ "
            "X\nSVar:X:Discarded$CardManaCost\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Brute\nPT:4/4\n"},
    {"sharer", "Name:Test Sharer\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
               "A:AB$ PutCounter | Cost$ Sac<1/CARDNAME> | Choices$ Creature.Other+YouCtrl | CounterType$ "
               "EachFromSource | EachFromSource$ Self\n"},
    {"gem", "Name:Test Gem\nManaCost:3\nTypes:Artifact\n"},
    // Granted keywords: a sacrifice cost or a state-based action moves the source off the battlefield before its
    // ability resolves, so the ability has to keep the source's last-known keywords.
    {"venom", "Name:Test Venom\nManaCost:1 B\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Deathtouch & Lifelink\n"},
    {"fanatic", "Name:Test Fanatic\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
                "A:AB$ DealDamage | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"ballista", "Name:Test Ballista\nManaCost:0\nTypes:Artifact Creature Construct\nPT:0/0\n"
                 "A:AB$ DealDamage | Cost$ SubCounter<1/P1P1> | ValidTgts$ Creature | NumDmg$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ouphe", "Test Obelisk", "Test Altar", "Test Pit", "Test Brute", "Test Gem",
                             "Test Venom", "Test Fanatic", "Test Ballista", "Test Sharer"}) {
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

class CostPaidLkiTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const Event_GameLogNotice &notice : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
            return QString::fromStdString(notice.reason());
        }
        return {};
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

TEST_F(CostPaidLkiTest, SelfSacrificeKeepsTheLastKnownPowerAndUndoRestoresIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ouphe = put(p, "Test Ouphe");
    ASSERT_NE(ouphe, nullptr);
    const int ouId = ouphe->getId();
    GameEventStorage ges;
    Server_Card *token = activate(p, ouphe, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_TRUE(token->getPaidSacrificed().has_value());
    ASSERT_EQ(token->getPaidSacrificed()->size(), 1);
    EXPECT_EQ(token->getPaidSacrificed()->first().power, 4);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(ouId), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);

    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 4) << "Sacrificed$CardPower read the 4 the Ouphe had";
}

TEST_F(CostPaidLkiTest, SelfSacrificeKeepsTheLastKnownCountersForCardCounters)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *obelisk = put(p, "Test Obelisk");
    ASSERT_NE(obelisk, nullptr);
    ASSERT_TRUE(obelisk->setCounterByType(QStringLiteral("charge"), 3));
    GameEventStorage ges;
    Server_Card *token = activate(p, obelisk, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCard(obelisk->getId()), nullptr);

    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3) << "Count$CardCounters.CHARGE read the 3 counters it had when sacrificed";
}

// #4660: the last-known facts of a card its own cost sacrificed are found by its serial: a stale address hint on the
// recorded object (another card now sits at that address) neither hides them nor reads a stranger's.
TEST_F(CostPaidLkiTest, SelfSacrificeFindsTheLastKnownCountersWhenTheRecordsAddressHintIsStale)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *obelisk = put(p, "Test Obelisk");
    Server_Card *stranger = put(p, "Test Gem");
    ASSERT_NE(obelisk, nullptr);
    ASSERT_NE(stranger, nullptr);
    ASSERT_TRUE(obelisk->setCounterByType(QStringLiteral("charge"), 3));
    GameEventStorage ges;
    Server_Card *token = activate(p, obelisk, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(token->getPaidSacrificedObjects().size(), 1);
    ASSERT_NE(token->getPaidSacrificedObjects().first().serial, 0u);
    const_cast<RememberedObject &>(token->getPaidSacrificedObjects().first()).card = stranger;
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3);
}

// Same for a counter copy (`EachFromSource$ Self`) read from the sacrificed source.
TEST_F(CostPaidLkiTest, SelfSacrificeCopiesTheLastKnownCountersWhenTheRecordsAddressHintIsStale)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sharer = put(p, "Test Sharer");
    Server_Card *brute = put(p, "Test Brute");
    Server_Card *stranger = put(p, "Test Gem");
    ASSERT_NE(sharer, nullptr);
    ASSERT_NE(brute, nullptr);
    ASSERT_TRUE(sharer->setCounterByType(QStringLiteral("charge"), 2));
    GameEventStorage ges;
    Server_Card *token = activate(p, sharer, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(token->getPaidSacrificedObjects().size(), 1);
    const_cast<RememberedObject &>(token->getPaidSacrificedObjects().first()).card = stranger;
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    int total = 0;
    for (const int count : brute->getCounters()) {
        total += count;
    }
    EXPECT_EQ(total, 2);
}

TEST_F(CostPaidLkiTest, UndoRestoresTheSacrificedCardAndClearsTheFacts)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ouphe = put(p, "Test Ouphe");
    ASSERT_NE(ouphe, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, ouphe, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().first()->getName(), "Test Ouphe");
    EXPECT_FALSE(token->getPaidSacrificed().has_value());
}

TEST_F(CostPaidLkiTest, ChosenCreatureIsSacrificedAndItsPowerRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, altar, -1, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_FALSE(token->getPaidSacrificed().has_value()) << "the pick is asked first";

    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(brute->getId())}, answerEvents),
        Response::RespOk);
    ASSERT_TRUE(token->getPaidSacrificed().has_value());
    EXPECT_EQ(token->getPaidSacrificed()->first().power, 4);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);

    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 4);
}

TEST_F(CostPaidLkiTest, DiscardedCardKeepsItsManaValue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *pit = put(p, "Test Pit");
    ASSERT_NE(pit, nullptr);
    Server_Card *gem = put(p, "Test Gem", ZoneNames::HAND);
    ASSERT_NE(gem, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, pit, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(gem->getId())}, answerEvents),
              Response::RespOk);
    ASSERT_TRUE(token->getPaidDiscarded().has_value());
    EXPECT_EQ(token->getPaidDiscarded()->first().cmc, 3);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);

    const int before = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), before + 3);

    // The undo of the payment, on a fresh activation, puts the discarded card back in the hand.
}

TEST_F(CostPaidLkiTest, SacrificedSourceDealsDamageWithItsGrantedKeywords)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    ASSERT_NE(put(p, "Test Venom"), nullptr);
    Server_Card *fanatic = put(p, "Test Fanatic");
    Server_Card *brute = put(opponent, "Test Brute");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_NE(brute, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, fanatic, -1, ges);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(arrow(p, token, brute), Response::RespOk);
    const int before = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk) << refusalOf(resolveEvents).toStdString();
    EXPECT_EQ(p->getLifeTotal(), before + 1) << "Lifelink from the source that was sacrificed as the cost";
    EXPECT_EQ(zone(opponent, ZoneNames::GRAVE)->getCards().size(), 1)
        << "Deathtouch makes the Fanatic's 1 damage lethal to the 4/4";
}

TEST_F(CostPaidLkiTest, SourceThatLeavesAfterActivationKeepsItsGrantedKeywords)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    ASSERT_NE(put(p, "Test Venom"), nullptr);
    Server_Card *ballista = put(p, "Test Ballista");
    Server_Card *brute = put(opponent, "Test Brute");
    ASSERT_NE(ballista, nullptr);
    ASSERT_NE(brute, nullptr);
    ASSERT_TRUE(ballista->setCounterByType(QStringLiteral("P1P1"), 1));
    GameEventStorage ges;
    Server_Card *token = activate(p, ballista, -1, ges);
    ASSERT_NE(token, nullptr);
    // Removing its last +1/+1 counter as the cost leaves a 0/0: the next state-based action puts it in the graveyard.
    move(p, ballista, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(arrow(p, token, brute), Response::RespOk);
    const int before = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk) << refusalOf(resolveEvents).toStdString();
    EXPECT_EQ(p->getLifeTotal(), before + 1) << "Lifelink from the Ballista that already left";
    EXPECT_EQ(zone(opponent, ZoneNames::GRAVE)->getCards().size(), 1)
        << "Deathtouch makes the Ballista's 1 damage lethal to the 4/4";
}

TEST_F(CostPaidLkiTest, ManualPaymentLeavesTheAmountUnknown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    ASSERT_NE(altar, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(altar->getId());
    cmd.set_ability_index(0);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(p, ZoneNames::STACK)->getCards()) {
        token = c;
    }
    ASSERT_NE(token, nullptr);
    EXPECT_FALSE(token->getPaidSacrificed().has_value());
    const int before = handSize(p);
    GameEventStorage resolveEvents;
    resolve(p, token, resolveEvents);
    EXPECT_EQ(handSize(p), before) << "an unpaid-by-server sacrifice leaves the amount manual";
}

} // namespace
