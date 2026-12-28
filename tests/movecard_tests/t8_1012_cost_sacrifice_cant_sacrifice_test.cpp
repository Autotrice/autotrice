/** @file t8_1012_cost_sacrifice_cant_sacrifice_test.cpp
 *  @brief t8-1012: sacrifice costs respect "can't be sacrificed" (Angel of Jubilation, Assault Suit, Yasharn) at the
 *         pick filter, the pick refusal, the SAC-X-SELF refusal, the mana-ability candidate list and a self-sacrifice.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"altar", "Name:Test Altar\nTypes:Artifact\nA:AB$ GainLife | Cost$ Sac<1/Creature> | LifeAmount$ 1 | "
              "SpellDescription$ Gain 1 life.\n"},
    {"martyr", "Name:Test Martyr\nManaCost:1 G\nTypes:Creature Martyr\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    {"rune", "Name:Test Rune\nTypes:Artifact\nS:Mode$ CantSacrifice | ValidCard$ Card.Self | ForCost$ True\n"
             "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> Sac<X/Creature> | LifeAmount$ 1 | SpellDescription$ Gain 1 "
             "life.\nSVar:X:Count$xPaid\n"},
    {"cairn", "Name:Test Cairn\nTypes:Artifact\n"
              "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> Sac<X/Creature> | LifeAmount$ 1 | SpellDescription$ Gain 1 "
              "life.\nSVar:X:Count$xPaid\n"},
    {"ashnod", "Name:Test Ashnod\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C\n"},
    {"treasure", "Name:Test Treasure\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ R\n"},
    {"jubilee", "Name:Test Jubilee\nManaCost:1 W W W\nTypes:Creature Angel\nPT:3/3\n"
                "S:Mode$ CantSacrifice | ValidCard$ Creature | ValidCause$ Spell,Activated | ForCost$ True\n"},
    {"yasharn", "Name:Test Yasharn\nManaCost:2 G W\nTypes:Creature Boar\nPT:4/4\n"
                "S:Mode$ CantSacrifice | ValidCard$ Permanent.nonLand | ValidCause$ Spell,Activated | ForCost$ True\n"},
    {"suit", "Name:Test Suit\nManaCost:4\nTypes:Artifact Equipment\n"
             "S:Mode$ CantSacrifice | ValidCard$ Creature.EquippedBy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Altar", "Test Martyr", "Test Rune", "Test Cairn", "Test Ashnod",
                             "Test Treasure", "Test Jubilee", "Test Yasharn", "Test Suit"}) {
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
    int x = -1;     ///< the X to pay; negative sends none
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class CostSacrificeCantSacrificeTest : public ::testing::Test
{
public:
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
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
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

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

Response::ResponseCode combatStep(Server_Player *p, Command_ConfirmCombat::Step step, GameEventStorage &ges)
{
    Command_ConfirmCombat cmd;
    cmd.set_step(step);
    cmd.set_force(true);
    ResponseContainer rc(0);
    return p->cmdConfirmCombat(cmd, rc, ges);
}
} // namespace

static Response::ResponseCode activate(Server_Player *p, const Server_Card *card)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(0);
    cmd.set_zone(ZoneNames::TABLE);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->cmdActivateAbility(cmd, rc, ges);
}

/// Activates @p source and pays its cost; returns the pay result (the stack token is the last stack card).
static Paid activateAndPay(CostSacrificeCantSacrificeTest &t, Server_Player *p, const Server_Card *source, int x = -1)
{
    EXPECT_EQ(activate(p, source), Response::RespOk);
    Server_Card *token = p->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    Pay opts;
    opts.x = x;
    const Paid paid = CostSacrificeCantSacrificeTest::pay(p, token, ges, opts);
    if (t.game->getPendingResolve()) {
        t.answer(p, 0);
    }
    return paid;
}

static QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

static Response::ResponseCode tapForMana(Server_Player *p,
                                         const Server_Card *card,
                                         GameEventStorage &ges,
                                         Response_TapForMana *out = nullptr,
                                         int sacrifice = -1)
{
    Command_TapForMana cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(0);
    if (sacrifice >= 0) {
        cmd.set_sacrifice_card_id(sacrifice);
    }
    ResponseContainer rc(0);
    const Response::ResponseCode code = p->cmdTapForMana(cmd, rc, ges);
    if (out) {
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            *out = *re;
        }
    }
    return code;
}

TEST_F(CostSacrificeCantSacrificeTest, APickedSacrificeIsOfferedWithoutTheStaticAndPaidWhenOnlyOneCandidate)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *bear = put(p, "Test Bear");
    const Paid paid = activateAndPay(*this, p, altar);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr) << "control: the bear is sacrificed";
}

TEST_F(CostSacrificeCantSacrificeTest, AngelOfJubileeKeepsACreatureOutOfAnAltarPick)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *bear = put(p, "Test Bear");
    put(players[1], "Test Jubilee");
    const Paid paid = activateAndPay(*this, p, altar);
    EXPECT_TRUE(paid.code != Response::RespOk || !paid.response.paid()) << "the pick is refused";
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(CostSacrificeCantSacrificeTest, AssaultSuitProtectsTheEquippedCreatureFromAnAltarPick)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *suit = put(p, "Test Suit");
    suit->setParentCard(bear);
    const Paid paid = activateAndPay(*this, p, altar);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_TRUE(paid.code != Response::RespOk || !paid.response.paid()) << "nothing was paid";
}

TEST_F(CostSacrificeCantSacrificeTest, YasharnKeepsANonlandPermanentOutOfAnAltarPick)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *altar = put(p, "Test Altar");
    Server_Card *bear = put(p, "Test Bear");
    put(players[1], "Test Yasharn");
    const Paid paid = activateAndPay(*this, p, altar);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_TRUE(paid.code != Response::RespOk || !paid.response.paid()) << "nothing was paid";
}

TEST_F(CostSacrificeCantSacrificeTest, ASelfSacrificePickIsRefusedWhileTheStaticHolds)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *martyr = put(p, "Test Martyr");
    put(players[1], "Test Jubilee");
    const Paid paid = activateAndPay(*this, p, martyr);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(martyr->getId()), nullptr);
    EXPECT_TRUE(paid.code != Response::RespOk || !paid.response.paid()) << "nothing was paid";
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(CostSacrificeCantSacrificeTest, AManaAltarOffersTheEquippedCreatureOnlyWithoutTheSuit)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ashnod = put(p, "Test Ashnod");
    Server_Card *bear = put(p, "Test Bear");
    GameEventStorage before;
    Response_TapForMana offered;
    ASSERT_EQ(tapForMana(p, ashnod, before, &offered), Response::RespOk);
    ASSERT_EQ(offered.sacrifice_candidates_size(), 1) << "control: the bear is offered";

    Server_Card *suit = put(p, "Test Suit");
    suit->setParentCard(bear);
    GameEventStorage ges;
    Response_TapForMana after;
    const Response::ResponseCode code = tapForMana(p, ashnod, ges, &after, bear->getId());
    EXPECT_NE(code, Response::RespOk);
    EXPECT_EQ(after.sacrifice_candidates_size(), 0);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(pool(p, "x"), 0);
}

TEST_F(CostSacrificeCantSacrificeTest, AManaAltarRefusesACreatureWhileAngelOfJubileeHoldsAndPaysWithout)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ashnod = put(p, "Test Ashnod");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *angel = put(players[1], "Test Jubilee");
    GameEventStorage ges;
    Response_TapForMana refused;
    EXPECT_NE(tapForMana(p, ashnod, ges, &refused, bear->getId()), Response::RespOk);
    EXPECT_EQ(refused.sacrifice_candidates_size(), 0);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(pool(p, "x"), 0);

    move(players[1], angel, ZoneNames::TABLE, ZoneNames::GRAVE);
    GameEventStorage again;
    EXPECT_EQ(tapForMana(p, ashnod, again, nullptr, bear->getId()), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(pool(p, "x"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr) << "undo brings the bear back";
    EXPECT_EQ(pool(p, "x"), 0);
}

TEST_F(CostSacrificeCantSacrificeTest, YasharnRefusesATreasureSacrificingItselfAndPaysWithoutIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *treasure = put(p, "Test Treasure");
    Server_Card *yasharn = put(players[1], "Test Yasharn");
    GameEventStorage ges;
    EXPECT_NE(tapForMana(p, treasure, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("sacrific")) << refusalOf(ges).toStdString();
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(treasure->getId()), nullptr);
    EXPECT_EQ(pool(p, "r"), 0);

    move(players[1], yasharn, ZoneNames::TABLE, ZoneNames::GRAVE);
    GameEventStorage again;
    ASSERT_EQ(tapForMana(p, treasure, again), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(treasure->getId()), nullptr);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(treasure->getId()), nullptr);
    EXPECT_EQ(pool(p, "r"), 0);
}

/// Activates @p source (`Sac<1/CARDNAME> Sac<X/Creature>`), pays, and picks @p victims at the prompt.
static Response::ResponseCode sacrificeWithPicks(CostSacrificeCantSacrificeTest &t,
                                                 Server_Player *p,
                                                 const Server_Card *source,
                                                 const QList<Server_Card *> &victims)
{
    EXPECT_EQ(activate(p, source), Response::RespOk);
    Server_Card *token = p->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage payEvents;
    EXPECT_EQ(CostSacrificeCantSacrificeTest::pay(p, token, payEvents).code, Response::RespOk);
    const PendingResolve *prompt = t.game->getPendingResolve();
    EXPECT_NE(prompt, nullptr) << "the creatures to sacrifice are asked";
    if (!prompt) {
        return Response::RespInternalError;
    }
    QStringList picks;
    for (const Server_Card *victim : victims) {
        picks << QStringLiteral("c%1").arg(victim->getId());
    }
    GameEventStorage answerEvents;
    return p->answerAltCostPay(*prompt, picks, answerEvents);
}

TEST_F(CostSacrificeCantSacrificeTest, ASelfSacrificeWithXOthersPaysWhenNothingStopsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cairn = put(p, "Test Cairn");
    Server_Card *bear = put(p, "Test Bear");
    EXPECT_EQ(sacrificeWithPicks(*this, p, cairn, {bear}), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(cairn->getId()), nullptr) << "control: the cairn is sacrificed";
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr) << "and the bear with it";
}

TEST_F(CostSacrificeCantSacrificeTest, ASelfSacrificeWithXOthersIsRefusedWhenTheSourceCantBeSacrificed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *rune = put(p, "Test Rune");
    Server_Card *bear = put(p, "Test Bear");
    EXPECT_NE(sacrificeWithPicks(*this, p, rune, {bear}), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(rune->getId()), nullptr);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr) << "the bear isn't sacrificed either";
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
}
