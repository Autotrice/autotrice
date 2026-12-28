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
// The global `RNG_Abstract *rng` is defined once in movecard_rng.cpp (grouped build), not here.
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/rules/card_script.h>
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
    {"spec", "Name:Test Specialist\nManaCost:2 U\nTypes:Creature Human\nPT:2/2\nK:Specialize:0\n"
             "AlternateMode:Specialize\n\nSPECIALIZE:WHITE\n\nName:Test Specialist White\nManaCost:2 U W\n"
             "Types:Creature Human\nPT:4/4\n\nSPECIALIZE:RED\n\nName:Test Specialist Red\nManaCost:2 U R\n"
             "Types:Creature Human\nPT:5/3\n\nSPECIALIZE:BLUE\n\nName:Test Specialist Blue\nManaCost:2 U\n"
             "Types:Creature Human\nPT:3/3\n\nSPECIALIZE:BLACK\n\nName:Test Specialist Black\nManaCost:2 U B\n"
             "Types:Creature Human\nPT:3/4\n\nSPECIALIZE:GREEN\n\nName:Test Specialist Green\nManaCost:2 U G\n"
             "Types:Creature Human\nPT:4/4\n"},
    {"whitecard", "Name:Test White Card\nManaCost:W\nTypes:Instant\n"},
    {"redcard", "Name:Test Red Card\nManaCost:R\nTypes:Instant\n"},
    {"wrcard", "Name:Test Gold Card\nManaCost:W R\nTypes:Instant\n"},
    {"gem", "Name:Test Gem\nManaCost:3\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Specialist", "Test White Card", "Test Red Card", "Test Gold Card", "Test Gem"}) {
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

class T8KwSpecializeTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

TEST(T8KwSpecializeParse, KeywordExpandsToAnActivatedSetStateAndFacesKeepTheirColour)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    ASSERT_EQ(script.faces.size(), 6);
    EXPECT_EQ(script.faces[1].specializeColor, QStringLiteral("WHITE"));
    EXPECT_EQ(script.faces[2].specializeColor, QStringLiteral("RED"));
    ASSERT_FALSE(script.faces[0].abilities.isEmpty());
    EXPECT_EQ(script.faces[0].abilities.last().api, QStringLiteral("SetState"));
    EXPECT_EQ(script.faces[0].abilities.last().param(QStringLiteral("Mode")), QStringLiteral("Specialize"));
}

TEST_F(T8KwSpecializeTest, DiscardedColourPicksTheFaceAndUndoRestoresIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spec = put(p, "Test Specialist");
    ASSERT_NE(spec, nullptr);
    Server_Card *red = put(p, "Test Red Card", ZoneNames::HAND);
    ASSERT_NE(red, nullptr);
    const QString before = spec->getActiveFace();
    GameEventStorage ges;
    Server_Card *token = activate(p, spec, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    const Paid paid = pay(p, token, payEvents);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(red->getId())}, answerEvents),
              Response::RespOk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(spec->getActiveFace(), QStringLiteral("Test Specialist Red"));
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(spec->getActiveFace(), before);
}

TEST_F(T8KwSpecializeTest, ColourlessDiscardIsNotOffered)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spec = put(p, "Test Specialist");
    ASSERT_NE(spec, nullptr);
    ASSERT_NE(put(p, "Test Gem", ZoneNames::HAND), nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, spec, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    pay(p, token, payEvents);
    // The only card in hand is colourless, so no discard can be chosen and the face never changes.
    EXPECT_TRUE(spec->getActiveFace().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(T8KwSpecializeTest, BasicLandDiscardSpecializesToItsColourAndUndoRestores)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spec = put(p, "Test Specialist");
    ASSERT_NE(spec, nullptr);
    Server_Card *forest = put(p, "Forest", ZoneNames::HAND);
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, spec, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a colourless basic land is a legal discard";
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(forest->getId())}, answerEvents),
        Response::RespOk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(spec->getActiveFace(), QStringLiteral("Test Specialist Green"));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_TRUE(spec->getActiveFace().isEmpty());
}

TEST_F(T8KwSpecializeTest, TwoColouredDiscardAsksWhichFace)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spec = put(p, "Test Specialist");
    ASSERT_NE(spec, nullptr);
    Server_Card *gold = put(p, "Test Gold Card", ZoneNames::HAND);
    ASSERT_NE(gold, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, spec, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(gold->getId())}, answerEvents),
              Response::RespOk);
    GameEventStorage resolveEvents;
    resolve(p, token, resolveEvents);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_TRUE(spec->getActiveFace().isEmpty()) << "nothing changes until the colour is chosen";
}

} // namespace
