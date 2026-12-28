/** @file put_counter_remember_test.cpp
 *  @brief `PutCounter | RememberPut$ / RememberCards$ True`: the permanents that got counters are remembered for the
 *         later links of the resolve (`Defined$ Remembered`), and the whole resolve undoes. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
    {"bolsterer", "Name:Test Bolsterer\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ PutCounter | Cost$ 0 | Bolster$ 1 | RememberPut$ True | SubAbility$ DBMore\n"
                  "SVar:DBMore:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"sleuth", "Name:Test Sleuth\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Discard | Cost$ 0 | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | Optional$ True | "
               "RememberDiscarded$ True | SubAbility$ DBInvestigate\n"
               "SVar:DBInvestigate:DB$ Investigate | Defined$ RememberedController | Num$ 1\n"},
    {"rememberer", "Name:Test Rememberer\nManaCost:2\nTypes:Creature Test\nPT:2/2\n"
                   "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | "
                   "SubAbility$ DBMore\n"
                   "SVar:DBMore:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 2\n"
                   "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | PowerUp$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Rememberer", "main");
    deck.addCard("Test Bolsterer", "main");
    deck.addCard("Test Sleuth", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PutCounterRememberTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int clues(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_clue_draw") ? 1 : 0;
        }
        return n;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&what}, zone(player, to), 0, 0), Response::RespOk);
    }

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode tryActivate(Server_Card *card, int index = 0)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    void finish(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    /// The generic cost `Command_PayCost` plans for @p token, as text.
    static std::string priced(Server_Player *player, const Server_Card *token)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(token->getId());
        cmd.set_preview(true);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : std::string();
    }
};

TEST_F(PutCounterRememberTest, RememberedPermanentGetsTheLaterLinkAndTheWholeResolveUndoes)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Rememberer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(card->counterIdForType(QStringLiteral("+1/+1"))), 3);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getCounter(card->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

TEST_F(PutCounterRememberTest, BolsterWithNoCreatureStillProducesAnEmptyRememberedList)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Bolsterer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    ASSERT_NE(stackTop(), nullptr);
    finish(stackTop());
    EXPECT_EQ(stackTop(), nullptr);
    EXPECT_EQ(card->getCounter(card->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

// Taking none of an Optional$ TgtChoose RememberDiscarded$ Discard (an up-to-N pick the discarder is asked, not a caster
// yes/no) leaves the memory known and empty, so the Investigate for RememberedController makes no Clues rather than
// being refused.
TEST_F(PutCounterRememberTest, DecliningTheOptionalDiscardMakesNoCluesForTheRememberedController)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Sleuth"));
    {
        // A card in hand to discard from (an empty hand is asked nothing).
        CardToMove toHand;
        toHand.set_card_id(0);
        GameEventStorage moveEvents;
        ASSERT_EQ(players[0]->moveCard(moveEvents, zone(players[0], ZoneNames::DECK), {&toHand},
                                       zone(players[0], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    ASSERT_GT(zone(players[0], ZoneNames::HAND)->getCards().size(), 0) << "a hand to discard from";
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    ASSERT_NE(stackTop(), nullptr);
    finish(stackTop());
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the discarder's up-to-N pick";
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    // no options: discard nothing
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(clues(players[0]), 0);
    EXPECT_EQ(stackTop(), nullptr) << "the resolve completed on the server instead of staying manual";
}

TEST_F(PutCounterRememberTest, PowerUpPutCounterActivatesOnce)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Rememberer"));
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getCounter(card->counterIdForType(QStringLiteral("+1/+1"))), 1);
    EXPECT_NE(tryActivate(card, 1), Response::RespOk);
}

} // namespace
