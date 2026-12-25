/** @file train_t8_584_assist_test.cpp
 *  @brief Assist (CR 702.132): the keyword line is recognised by the support check (not an unknown keyword), and the
 *         server refuses to auto-pay it: CostPayer has no second payer, so the caster would be charged full
 *         price. Made-up cards in Forge syntax; a malformed line is not recognised.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

// A spell with a required extra cost the server can't read (Blight is not automated yet): it can't know which one
// the caster takes, so it must not charge the printed cost silently. (A choice the server can read is asked at cast
// instead: see t8_560_required_extra_cost_ask_which_cost_at_test.cpp.)
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"assist", "Name:Test Choice Cost\nManaCost:B\nTypes:Sorcery\nK:Assist\n"
               "A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"},
    // The same printed cost without the keyword: the server prices it and pays it by itself.
    {"plain", "Name:Test Plain Cost\nManaCost:B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Choice Cost", "Test Plain Cost"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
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

/// What a payment sends along with the request.
struct Pay
{
    bool hasPayment = false;
    int b = 0;
};

class AssistAutoPayTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        game->setActivePhase(3); // first main phase: a sorcery may be cast
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to; returns it.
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

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                ASSERT_TRUE(counter->setCount(value) || counter->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name.toStdString();
    }

    /// Command_PayCost for @p spell, reading the Response_PayCost back.
    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        if (p.hasPayment) {
            cmd.mutable_payment()->set_b(p.b);
        }
        ResponseContainer payRc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, payRc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(payRc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer undoRc(0);
        return player->cmdUndoMana(cmd, undoRc, ges);
    }
};


rules::FaceSupport supportFor(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    EXPECT_FALSE(script.faces.isEmpty());
    return rules::checkSupport(script.faces[0]);
}
} // namespace

TEST(AssistKeyword, RecognisedButStillManual)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist\n"
                                                  "A:SP$ Draw | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2\n"
                                                  "Oracle:Assist\\nTwo target players each draw a card.\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    const rules::KeywordSupport &line = support.keywordLines[0];
    EXPECT_TRUE(line.recognised);
    EXPECT_FALSE(line.parsed) << "no second payer exists, so auto-pay must stay refused";
    ASSERT_EQ(line.reasons.size(), 1);
    EXPECT_EQ(line.reasons[0], QStringLiteral("keyword:Assist.payment"));
}

TEST(AssistKeyword, ParameterisedLineIsAShapeProblem)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist:3\n"
                                                  "A:SP$ Draw | Defined$ You\n"
                                                  "Oracle:x\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].reasons.contains(QStringLiteral("keyword:Assist.shape")));
}

// Assist (CR 702.132): another player pays part of the cost, so the server refuses to auto-pay the full cost.
TEST_F(AssistAutoPayTest, AutoPayIsRefusedSoTheCasterIsNotChargedFullPrice)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(p, "b", 1);

    GameEventStorage ges;
    const Paid asked = pay(p, spell, ges);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.hasResponse);
    EXPECT_EQ(asked.response.status(), Response_PayCost::NEEDS_CHOICE);
    EXPECT_FALSE(asked.response.paid());
    EXPECT_TRUE(asked.hasIssueContaining("cost may be changed"));
    EXPECT_TRUE(asked.hasIssueContaining("check the payment"));
    EXPECT_TRUE(asked.hasIssueContaining("Test Choice Cost"));
    EXPECT_EQ(pool(p, "b"), 1) << "no mana is spent before the caster confirms";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}
