/** @file sacrificed_link_gate_test.cpp
 *  @brief ConditionDefined$ Sacrificed / Discarded on a later link of an activated ability reads the facts recorded
 *         when its cost sacrificed or discarded a card; missing facts leave the link manual, never false. Scripts are
 *         made-up cards.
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
    // Made-up cards in Forge syntax. Each altar sacrifices a creature and gains 1 life; the later link gains 5 more
    // if the sacrificed card matches.
    {"altar", "Name:Test Altar\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ GainLife | Cost$ Sac<1/Creature> | Defined$ You | LifeAmount$ 1 | SubAbility$ DBBonus\n"
              "SVar:DBBonus:DB$ GainLife | Defined$ You | LifeAmount$ 5 | ConditionDefined$ Sacrificed | "
              "ConditionPresent$ Card.Green\n"},
    {"tokenaltar", "Name:Test Token Altar\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ GainLife | Cost$ Sac<1/Creature> | Defined$ You | LifeAmount$ 1 | SubAbility$ DBBonus\n"
                   "SVar:DBBonus:DB$ GainLife | Defined$ You | LifeAmount$ 5 | ConditionDefined$ Sacrificed | "
                   "ConditionPresent$ Card.token\n"},
    {"selfaltar", "Name:Test Self Altar\nManaCost:G\nTypes:Creature Brute\nPT:1/1\n"
                  "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> | Defined$ You | LifeAmount$ 1 | SubAbility$ DBBonus\n"
                  "SVar:DBBonus:DB$ GainLife | Defined$ You | LifeAmount$ 5 | ConditionDefined$ Sacrificed | "
                  "ConditionPresent$ Card.Green\n"},
    // Discards a card, draws one, then gains 5 more if the discarded card was a creature card.
    {"rummager", "Name:Test Rummager\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ Draw | Cost$ T Discard<1/Card> | NumCards$ 1 | SubAbility$ DBBonus\n"
                 "SVar:DBBonus:DB$ GainLife | Defined$ You | LifeAmount$ 5 | ConditionDefined$ Discarded | "
                 "ConditionPresent$ Card.Creature\n"},
    {"devourer",
     "Name:Test Devourer\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Sacrificed | ValidCard$ Creature.!token+Other | ValidPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Brute\nPT:4/4\n"},
    {"imp", "Name:Test Imp\nManaCost:1 B\nTypes:Creature Imp\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Altar", "Test Token Altar", "Test Self Altar", "Test Brute", "Test Imp",
                             "Test Devourer", "Test Rummager"}) {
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

class SacrificedLinkGateTest : public ::testing::Test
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Activates @p altar, picks @p victim to sacrifice and returns the stack item (null when something refused).
    Server_Card *sacrificeFor(Server_Player *p, Server_Card *altar, Server_Card *victim)
    {
        GameEventStorage ges;
        Server_Card *token = activate(p, altar, -1, ges);
        EXPECT_NE(token, nullptr);
        if (!token) {
            return nullptr;
        }
        GameEventStorage payEvents;
        EXPECT_EQ(pay(p, token, payEvents).code, Response::RespOk);
        EXPECT_NE(game->getPendingResolve(), nullptr);
        if (!game->getPendingResolve()) {
            return nullptr;
        }
        GameEventStorage answerEvents;
        EXPECT_EQ(
            p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(victim->getId())}, answerEvents),
            Response::RespOk);
        return token;
    }
};

TEST_F(SacrificedLinkGateTest, MatchingSacrificeRunsTheGatedLink)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(brute, nullptr);
    Server_Card *token = sacrificeFor(p, altar, brute);
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(p), before + 6);
}

TEST_F(SacrificedLinkGateTest, NonMatchingSacrificeSkipsTheGatedLink)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *imp = put(p, "Test Imp");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(imp, nullptr);
    Server_Card *token = sacrificeFor(p, altar, imp);
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(p), before + 1);
}

TEST_F(SacrificedLinkGateTest, SelfSacrificeIsRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *self = put(p, "Test Self Altar");
    ASSERT_NE(self, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, self, -1, ges);
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(p), before + 6) << "the sacrificed card was a Brute";
}

TEST_F(SacrificedLinkGateTest, SacrificedTokenIsRead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Token Altar");
    Server_Card *brute = put(p, "Test Brute");
    Server_Card *imp = put(p, "Test Imp");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(brute, nullptr);
    ASSERT_NE(imp, nullptr);
    imp->setDestroyOnZoneChange(true); // a token for the rules: facts.isToken
    {
        Server_Card *token = sacrificeFor(p, altar, imp);
        ASSERT_NE(token, nullptr);
        const int before = life(p);
        GameEventStorage resolveEvents;
        ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
        EXPECT_EQ(life(p), before + 6) << "a token was sacrificed";
    }
    Server_Card *token = sacrificeFor(p, altar, brute);
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(p), before + 1) << "a card is not a token";
}

TEST_F(SacrificedLinkGateTest, MissingFactsLeaveTheLinkManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(brute, nullptr);
    Server_Card *token = sacrificeFor(p, altar, brute);
    ASSERT_NE(token, nullptr);
    token->setPaidCards(std::nullopt, std::nullopt);
    const int before = life(p);
    GameEventStorage resolveEvents;
    EXPECT_NE(resolve(p, token, resolveEvents), Response::RespOk) << "unknown facts: the effect stays manual";
    EXPECT_EQ(life(p), before) << "a refusal changes nothing";
    EXPECT_EQ(token->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(SacrificedLinkGateTest, UndoClearsTheFactsAndRestoresTheCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(brute, nullptr);
    Server_Card *token = sacrificeFor(p, altar, brute);
    ASSERT_NE(token, nullptr);
    ASSERT_TRUE(token->getPaidSacrificed().has_value());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(token->getPaidSacrificed().has_value());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(SacrificedLinkGateTest, DiscardedCreatureCardRunsTheGatedLink)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *rummager = put(p, "Test Rummager");
    Server_Card *discarded = put(p, "Test Brute", ZoneNames::HAND);
    ASSERT_NE(rummager, nullptr);
    ASSERT_NE(discarded, nullptr);
    Server_Card *token = sacrificeFor(p, rummager, discarded); // the same pick, for a discard cost
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    const int hand = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), hand + 1) << "the draw happens";
    EXPECT_EQ(life(p), before + 5);
}

TEST_F(SacrificedLinkGateTest, DiscardedNonCreatureCardSkipsTheGatedLink)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *rummager = put(p, "Test Rummager");
    Server_Card *discarded = put(p, "Forest", ZoneNames::HAND);
    ASSERT_NE(rummager, nullptr);
    ASSERT_NE(discarded, nullptr);
    Server_Card *token = sacrificeFor(p, rummager, discarded); // the same pick, for a discard cost
    ASSERT_NE(token, nullptr);
    const int before = life(p);
    const int hand = handSize(p);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(handSize(p), hand + 1) << "the draw happens";
    EXPECT_EQ(life(p), before + 0);
}

TEST_F(SacrificedLinkGateTest, MissingDiscardFactsLeaveTheLinkManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *rummager = put(p, "Test Rummager");
    Server_Card *brute = put(p, "Test Brute", ZoneNames::HAND);
    ASSERT_NE(rummager, nullptr);
    ASSERT_NE(brute, nullptr);
    Server_Card *token = sacrificeFor(p, rummager, brute);
    ASSERT_NE(token, nullptr);
    token->setPaidCards(std::nullopt, std::nullopt);
    const int before = life(p);
    const int hand = handSize(p);
    GameEventStorage resolveEvents;
    EXPECT_NE(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(life(p), before);
    EXPECT_EQ(handSize(p), hand) << "a refusal changes nothing";
}

// DR2a: Defined$ TriggeredCard on a Sacrificed trigger is the card in the graveyard it was sacrificed to.
TEST_F(SacrificedLinkGateTest, TriggeredCardIsTheSacrificedCardInTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *devourer = put(p, "Test Devourer");
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(devourer, nullptr);
    ASSERT_NE(brute, nullptr);
    ASSERT_NE(sacrificeFor(p, altar, brute), nullptr);

    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the devourer's trigger is offered for the sacrifice";
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, offer, resolveEvents), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Brute"));
}

} // namespace
