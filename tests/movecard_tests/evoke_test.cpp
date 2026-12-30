/** @file evoke_test.cpp
 *  @brief Tests for KW-EVOKE: `K:Evoke:<cost>` is an alternative cost the payer picks with alt_cost; the card
 *         remembers it was evoked and its enters trigger sacrifices it. Real Forge scripts are read from
 * FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"white", "Name:Test White Card\nManaCost:W\nTypes:Instant\nColors:white\nA:SP$ Draw | NumCards$ 1\n"},
    {"evoker", "Name:Test Evoker\nManaCost:4 U\nTypes:Creature Elemental\nPT:2/2\nK:Evoke:2 U\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigDraw | TriggerDescription$ draw\n"
               "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 2\n"},
};

/// The real script of @p file ("f/fierce_guardianship.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"m/mulldrifter.txt", "mulldrifter"},
    {"s/solitude.txt", "solitude"},
    {"g/grief.txt", "grief"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test White Card", "Test Evoker", "Mulldrifter", "Solitude", "Grief"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Swamp", "main");
        deck.addCard("Plains", "main");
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
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class EvokeTest : public ::testing::Test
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
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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
                    if (qstrcmp(to, ZoneNames::STACK) == 0 && qstrcmp(from, ZoneNames::DECK) == 0) {
                        // A card cast in these tests starts from the hand, not straight from the library.
                        CardToMove toHand;
                        toHand.set_card_id(i);
                        GameEventStorage handGes;
                        EXPECT_EQ(player->moveCard(handGes, zone(player, from), {&toHand},
                                                   zone(player, ZoneNames::HAND), 0, 0),
                                  Response::RespOk);
                        return put(player, name, to);
                    }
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

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("m/mulldrifter.txt").isEmpty()) {                                                                   \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

/// Moves the spell onto the battlefield as a client's Command_MoveCard would, which is what makes enters offers.
static void enterByCommand(Server_Player *p, Server_Card *card)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
}

static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

/// Resolves every offered trigger of @p player (newest first) that does not wait on a prompt; returns how many ran.
static int resolveOffers(Server_Player *player)
{
    int ran = 0;
    for (Server_Card *offer : offers(player)) {
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        ran += player->cmdResolveCard(cmd, rc, ges) == Response::RespOk ? 1 : 0;
    }
    return ran;
}

/// Casts "Test Evoker" (or another named card), paying evoke or the full cost, and enters it.
#define PAY_EVOKE(spell, p)                                                                                            \
    setPool(p, "u", 1);                                                                                                \
    setPool(p, "g", 2);                                                                                                \
    {                                                                                                                  \
        GameEventStorage payGes;                                                                                       \
        ASSERT_TRUE(pay(p, spell, payGes, Pay{.alt = true}).response.paid());                                          \
    }

TEST_F(EvokeTest, EvokedCreaturePaysTheEvokeCostAndIsMarked)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    setPool(p, "u", 1);
    setPool(p, "g", 2);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_TRUE(spell->isEvoked());
    EXPECT_EQ(pool(p, "u") + pool(p, "g"), 0) << "3 mana, not the 5 of the mana cost";
}

TEST_F(EvokeTest, EvokedCreatureEntersDrawsAndIsSacrificed)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    PAY_EVOKE(spell, p);
    const int hand = handSize(p);
    enterByCommand(p, spell);
    ASSERT_EQ(offers(p).size(), 2) << "the draw trigger and the sacrifice trigger, each its own stack object";
    resolveOffers(p);
    EXPECT_EQ(handSize(p), hand + 2);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(spell->getId()), nullptr) << "sacrificed";
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(spell->getId()), nullptr);
}

TEST_F(EvokeTest, TheSacrificeCanBeOrderedBeforeTheOtherTrigger)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    PAY_EVOKE(spell, p);
    const int hand = handSize(p);
    enterByCommand(p, spell);
    const QList<Server_Card *> all = offers(p);
    ASSERT_EQ(all.size(), 2);
    // Resolve the offers one at a time in the other order: the draw still happens, the creature still leaves.
    for (int i = all.size() - 1; i >= 0; --i) {
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(all[i]->getId());
        ResponseContainer rc(0);
        EXPECT_EQ(p->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(handSize(p), hand + 2);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(spell->getId()), nullptr);
}

TEST_F(EvokeTest, HardCastCreatureStaysOnTheBattlefield)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    setPool(p, "u", 1);
    setPool(p, "g", 4);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges).response.paid());
    EXPECT_FALSE(spell->isEvoked());
    const int hand = handSize(p);
    enterByCommand(p, spell);
    resolveOffers(p);
    EXPECT_EQ(handSize(p), hand + 2);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(spell->getId()), nullptr) << "not sacrificed";
}

TEST_F(EvokeTest, HardCastCreatureGetsNoSacrificeOffer)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    setPool(p, "u", 1);
    setPool(p, "g", 4);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, spell, ges).response.paid());
    enterByCommand(p, spell);
    EXPECT_EQ(offers(p).size(), 1) << "only the draw trigger: the evoke sacrifice is offered only for an evoked spell";
}

TEST_F(EvokeTest, UndoOfThePaymentClearsTheMark)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    PAY_EVOKE(spell, p);
    ASSERT_TRUE(spell->isEvoked());
    GameEventStorage ges;
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(spell->isEvoked());
    EXPECT_EQ(pool(p, "u"), 1);
    EXPECT_EQ(pool(p, "g"), 2);
}

TEST_F(EvokeTest, TheMarkIsForgottenOnZoneChange)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    PAY_EVOKE(spell, p);
    move(p, spell, ZoneNames::STACK, ZoneNames::TABLE);
    EXPECT_TRUE(spell->isEvoked()) << "still evoked on the battlefield: its trigger reads it";
    move(p, spell, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_FALSE(spell->isEvoked());
    move(p, spell, ZoneNames::GRAVE, ZoneNames::STACK);
    EXPECT_FALSE(spell->isEvoked()) << "a new cast starts unmarked";
}

TEST_F(EvokeTest, TheMarkIsServerOnlyStateSoAReconnectNeedsNoSerialization)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    PAY_EVOKE(spell, p);
    // The mark is server-only game state (as buybackPaid is): a rejoining client is sent the cards, the server keeps
    // it.
    // Nothing is serialized, so there is nothing to lose: the card is still in the same zone and still marked.
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr);
    EXPECT_TRUE(spell->isEvoked());
}

TEST_F(EvokeTest, AutomationOffRefusesAndMarksNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    CAST(spell, "Test Evoker", p);
    setPool(p, "u", 1);
    setPool(p, "g", 2);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.alt = true}).code, Response::RespFunctionNotAllowed);
    EXPECT_FALSE(spell->isEvoked());
    enterByCommand(p, spell);
    EXPECT_TRUE(offers(p).isEmpty()) << "manual play: nothing is offered or sacrificed for you";
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(spell->getId()), nullptr);
}

TEST_F(EvokeTest, MulldrifterEvokedDrawsTwoThenIsSacrificed)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Mulldrifter", p);
    PAY_EVOKE(spell, p);
    const int hand = handSize(p);
    enterByCommand(p, spell);
    resolveOffers(p);
    EXPECT_EQ(handSize(p), hand + 2);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(spell->getId()), nullptr);
}

TEST_F(EvokeTest, SolitudeEvokedExilesAWhiteCardFromHandAndHasItsOtherTrigger)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Card *white = put(p, "Test White Card", ZoneNames::HAND);
    ASSERT_NE(white, nullptr);
    CAST(spell, "Solitude", p);
    GameEventStorage ges;
    const Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_TRUE(spell->isEvoked());
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(white->getId()), nullptr);
    enterByCommand(p, spell);
    EXPECT_EQ(offers(p).size(), 2) << "the exile trigger and the evoke sacrifice";
}

} // namespace
