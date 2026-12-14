/** @file turned_face_up_test.cpp
 *  @brief W20-5 TURNED-FACE-UP: `Mode$ TurnFaceUp` triggers with ValidCause$ (who turned the permanent up) and
 *         TriggerZones$ Graveyard / Command, both as specs and as offers on a server. Turning a card up is not
 *         entering the battlefield (CR 708.8), and a face-down card stays hidden until it is turned up.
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
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"morpher", "Name:Test Morpher\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nK:Morph:G\n"},
    {"youwatcher", "Name:Test You Watcher\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                   "T:Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ SpellAbility.YouCtrl | Execute$ TrigDraw | "
                   "TriggerZones$ Battlefield | TriggerDescription$ you turn one up\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"oppwatcher", "Name:Test Opp Watcher\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                   "T:Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ SpellAbility.OppCtrl | Execute$ TrigDraw | "
                   "TriggerZones$ Battlefield | TriggerDescription$ an opponent turns one up\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"anywatcher", "Name:Test Any Watcher\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                   "T:Mode$ TurnFaceUp | ValidCard$ Permanent | Execute$ TrigDraw | TriggerZones$ Battlefield | "
                   "TriggerDescription$ any turn up\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"gravewatcher", "Name:Test Grave Watcher\nManaCost:1 U\nTypes:Creature Spirit\nPT:1/1\n"
                     "T:Mode$ TurnFaceUp | ValidCard$ Permanent | Execute$ TrigDraw | TriggerZones$ Graveyard | "
                     "TriggerDescription$ any turn up, from the graveyard\n"
                     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"cmdwatcher", "Name:Test Command Watcher\nManaCost:1 U\nTypes:Creature Spirit\nPT:1/1\n"
                   "T:Mode$ TurnFaceUp | ValidCard$ Permanent | Execute$ TrigDraw | TriggerZones$ Command | "
                   "TriggerDescription$ any turn up, from the command zone\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"etbwatcher", "Name:Test Enter Watcher\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Permanent | "
                   "Execute$ TrigDraw | TriggerZones$ Battlefield | TriggerDescription$ a permanent enters\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
};


std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Morpher", "Test You Watcher", "Test Opp Watcher", "Test Any Watcher", "Test Enter Watcher",
                            "Test Grave Watcher", "Test Command Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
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

class TurnedUpTest : public ::testing::Test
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

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)


/// Moves @p card between the sender's zones as a client's Command_MoveCard does, face down when asked.
static Response::ResponseCode moveByCommand(Server_Player *p, Server_Card *card, const char *from, const char *to,
                                            bool faceDown)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(from);
    auto *moved = cmd->mutable_cards_to_move()->add_card();
    moved->set_card_id(card->getId());
    moved->set_face_down(faceDown);
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(to);
    cmd->set_x(qstrcmp(to, ZoneNames::STACK) == 0 ? -1 : 0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->processGameCommand(command, rc, ges);
}

/// Sends Command_FlipCard face up for @p card on the sender's battlefield, paying its cost when @p payCost is set.
static Response::ResponseCode turnFaceUp(Server_Player *p, Server_Card *card, bool payCost)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_FlipCard::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(card->getId());
    cmd->set_face_down(false);
    cmd->set_pay_cost(payCost);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->processGameCommand(command, rc, ges);
}

/// Finds the card called @p name in the hand or library of @p p, moves it to hand and returns it.
static Server_Card *inHand(Server_Player *p, const QString &name)
{
    for (Server_Card *card : p->getZones().value(ZoneNames::HAND)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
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

} // namespace

namespace
{
rules::TriggerSpec specOf(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}
} // namespace

// ---- spec: ValidCause$ and TriggerZones$ are read ----

TEST(TurnedFaceUpSpec, ValidCauseFormsAreSupported)
{
    for (const char *cause : {"SpellAbility.YouCtrl", "SpellAbility.OppCtrl"}) {
        const rules::TriggerSpec spec = specOf(QStringLiteral("Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ ") +
                                               cause + " | Execute$ TrigDraw | TriggerZones$ Battlefield");
        EXPECT_TRUE(spec.unsupported.isEmpty()) << cause << ": " << spec.unsupported.join(",").toStdString();
    }
}

TEST(TurnedFaceUpSpec, OtherCausesStayManual)
{
    const rules::TriggerSpec spec = specOf("Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ Card.Self | "
                                           "Execute$ TrigDraw | TriggerZones$ Battlefield");
    EXPECT_FALSE(spec.unsupported.isEmpty());
}

TEST(TurnedFaceUpSpec, GraveyardAndCommandWatchersAreSupported)
{
    for (const char *zone : {"Graveyard", "Command"}) {
        const rules::TriggerSpec spec = specOf(QStringLiteral("Mode$ TurnFaceUp | ValidCard$ Permanent.YouCtrl | "
                                                              "Execute$ TrigChange | TriggerZones$ ") + zone);
        EXPECT_TRUE(spec.unsupported.isEmpty()) << zone << ": " << spec.unsupported.join(",").toStdString();
    }
    const rules::TriggerSpec stack = specOf("Mode$ TurnFaceUp | ValidCard$ Permanent | Execute$ T | TriggerZones$ Stack");
    EXPECT_FALSE(stack.unsupported.isEmpty());
}

TEST(TurnedFaceUpSpec, CauseIsJudgedFromTheWatchersSide)
{
    const rules::TriggerModeRegistry &registry = rules::TriggerModeRegistry::instance();
    const rules::TriggerMode *mode = registry.find("TurnFaceUp");
    ASSERT_NE(mode, nullptr);
    const rules::TriggerEventRule &rule = mode->events.first();
    rules::TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    const rules::TriggerSpec you = specOf("Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ SpellAbility.YouCtrl | "
                                          "Execute$ T | TriggerZones$ Battlefield");
    const rules::TriggerSpec opp = specOf("Mode$ TurnFaceUp | ValidCard$ Permanent | ValidCause$ SpellAbility.OppCtrl | "
                                          "Execute$ T | TriggerZones$ Battlefield");
    // Cause not known (a plain flip): neither side's trigger is offered.
    EXPECT_FALSE(rule.matches(you, context));
    EXPECT_FALSE(rule.matches(opp, context));
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(rule.matches(you, context));
    EXPECT_FALSE(rule.matches(opp, context));
    context.sourceIsController = false;
    EXPECT_FALSE(rule.matches(you, context));
    EXPECT_TRUE(rule.matches(opp, context));
}

// ---- server ----

/// Casts @p name face down from hand and lets it enter the battlefield face down; returns the permanent.
#define MORPH_ONTO_TABLE(card, name, p)                                                                                \
    Server_Card *card = put(p, name, ZoneNames::HAND);                                                                 \
    ASSERT_NE(card, nullptr);                                                                                          \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);                      \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::STACK, ZoneNames::TABLE, true), Response::RespOk);                     \
    ASSERT_TRUE(card->getFaceDown())

// Paying the morph cost is the controller's own doing: their "you turn a permanent up" watcher is offered.
TEST_F(TurnedUpTest, MorphPaymentIsCausedByItsController)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *watcher = put(p, "Test You Watcher");
    ASSERT_NE(watcher, nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    EXPECT_FALSE(morpher->getFaceDown());
    EXPECT_EQ(offers(p).size(), before + 1);
}

// An opponent's "you turn a permanent up" watcher is not offered when I pay for mine; their "an opponent turns one
// up" watcher is.
TEST_F(TurnedUpTest, OpponentsWatchersJudgeTheCauseFromTheirSide)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *q = players[1];
    ASSERT_NE(put(q, "Test You Watcher"), nullptr);
    ASSERT_NE(put(q, "Test Opp Watcher"), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(q).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    ASSERT_EQ(offers(q).size(), before + 1);
    EXPECT_EQ(offers(q).last()->getName(), QStringLiteral("Test Opp Watcher"));
}

// A plain flip is the players' own business: who turned it up is not known, so a ValidCause$ trigger stays manual,
// while a trigger with no ValidCause$ still fires as it did.
TEST_F(TurnedUpTest, PlainFlipLeavesCauseTriggersManual)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test You Watcher"), nullptr);
    ASSERT_NE(put(p, "Test Any Watcher"), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, false), Response::RespOk);
    ASSERT_EQ(offers(p).size(), before + 1);
    EXPECT_EQ(offers(p).last()->getName(), QStringLiteral("Test Any Watcher"));
}

// A refused payment changes nothing: still face down, nothing offered, and the hidden card is not named.
TEST_F(TurnedUpTest, RefusedPaymentChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test You Watcher"), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    const int before = offers(p).size();
    EXPECT_NE(turnFaceUp(p, morpher, true), Response::RespOk);
    EXPECT_TRUE(morpher->getFaceDown());
    EXPECT_EQ(offers(p).size(), before);
}

// Undoing the payment turns the permanent back face down; the paid mana returns.
TEST_F(TurnedUpTest, UndoPaymentTurnsItBackDown)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(morpher->getFaceDown());
    EXPECT_EQ(pool(p, "g"), 1);
}

// CR 708.8: turning a permanent face up is not entering the battlefield, so an enter trigger does not fire.
TEST_F(TurnedUpTest, TurningUpIsNotEntering)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Enter Watcher"), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    EXPECT_EQ(offers(p).size(), before);
}

// A watcher whose trigger works from the graveyard is offered when a face-down permanent is turned up for real.
TEST_F(TurnedUpTest, GraveyardWatcherFires)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *watcher = put(p, "Test Grave Watcher", ZoneNames::GRAVE);
    ASSERT_NE(watcher, nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    ASSERT_EQ(offers(p).size(), before + 1);
    EXPECT_EQ(offers(p).last()->getName(), QStringLiteral("Test Grave Watcher"));
}

// The same card anywhere its trigger does not work (battlefield, hand) stays silent.
TEST_F(TurnedUpTest, GraveyardWatcherElsewhereIsSilent)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Grave Watcher", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(p, "Test Grave Watcher", ZoneNames::HAND), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    EXPECT_EQ(offers(p).size(), before);
}

// A watcher in the command zone is offered when a face-down permanent is turned up.
TEST_F(TurnedUpTest, CommandWatcherFires)
{
    startGame(true);
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Command Watcher", ZoneNames::COMMAND), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    ASSERT_EQ(offers(p).size(), before + 1);
    EXPECT_EQ(offers(p).last()->getName(), QStringLiteral("Test Command Watcher"));
}

// The command-zone card in the graveyard or on the battlefield stays silent.
TEST_F(TurnedUpTest, CommandWatcherElsewhereIsSilent)
{
    startGame(true);
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Command Watcher", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Command Watcher", ZoneNames::TABLE), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    EXPECT_EQ(offers(p).size(), before);
}

// One undo takes back the turn-up and the offered trigger together.
TEST_F(TurnedUpTest, UndoTakesBackTheGraveyardOffer)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Grave Watcher", ZoneNames::GRAVE), nullptr);
    MORPH_ONTO_TABLE(morpher, "Test Morpher", p);
    setPool(p, "g", 1);
    const int before = offers(p).size();
    ASSERT_EQ(turnFaceUp(p, morpher, true), Response::RespOk);
    ASSERT_EQ(offers(p).size(), before + 1);
    GameEventStorage ges;
    ASSERT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(morpher->getFaceDown());
    EXPECT_EQ(offers(p).size(), before);
    EXPECT_EQ(pool(p, "g"), 1);
}
