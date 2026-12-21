/** @file miracle_test.cpp
 *  @brief Tests for K:Miracle (KW-MIRACLE): the first card a player draws in a turn, if it has miracle (printed, or
 *         granted in hand by a Lorehold-style static), may be revealed and cast for its miracle cost.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"miracle", "Name:Test Miracle\nManaCost:5 R\nTypes:Sorcery\nK:Miracle:R\nA:SP$ Draw | NumCards$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:4 R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"historian", "Name:Test Historian\nManaCost:3 R W\nTypes:Creature Dragon\nPT:5/5\n"
                  "S:Mode$ Continuous | Affected$ Card.Instant+YouOwn,Card.Sorcery+YouOwn | AffectedZone$ Hand | "
                  "AddKeyword$ Miracle:2 | Description$ Each instant and sorcery card in your hand has miracle {2}.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Miracle", "main");
    deck.addCard("Test Bolt", "main");
    deck.addCard("Test Historian", "main");
    return deck.writeToString_Native().toStdString();
}

class MiracleTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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
                          .maxPlayers = 3,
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
        for (int i = 0; i < 3; ++i) {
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

    /// Starts a fresh turn (the opening hand counts as cards drawn in the first one), puts @p name on top of
    /// player 0's library and draws one card.
    Server_Card *drawOnTopOfLibrary(const QString &name, int count = 1)
    {
        game->nextTurn();
        Server_Card *card = onTop(name);
        draw(count);
        return card;
    }

    /// Moves @p name (through the hand) to the top of player 0's library.
    Server_Card *onTop(const QString &name)
    {
        if (!find(players[0], ZoneNames::HAND, name)) {
            put(players[0], name, ZoneNames::HAND);
        }
        Server_Card *card = put(players[0], name, ZoneNames::DECK);
        EXPECT_NE(card, nullptr);
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), card);
        return card;
    }

    void draw(int count)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The same draw, keeping the events so a test can read what the others were sent.
    void drawEvents(int count, GameEventStorage &ges)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The prompt sent to everyone but the responder.
    static Event_PromptRequest othersPrompt(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending ? pending->promptId : 0);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[0]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QString previewCost(Server_Card *spell)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? QString::fromStdString(re->cost()) : QStringLiteral("<no response>");
    }

    static Server_Card *find(Server_Player *player, const char *z, const QString &name)
    {
        for (Server_Card *c : zone(player, z)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }
};

TEST_F(MiracleTest, TheFirstCardDrawnWithMiracleAsksItsOwner)
{
    startGame();
    Server_Card *card = drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), card);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->miracle);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(pending->cardId, card->getId());
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(pending->spec.options.first().label, QStringLiteral("Cast it for R"));
}

// A card in hand is hidden: the others get the prompt without the card's id, name or cost.
TEST_F(MiracleTest, OtherPlayersAreNotToldWhichCardWasDrawn)
{
    startGame();
    game->nextTurn();
    onTop(QStringLiteral("Test Miracle"));
    GameEventStorage ges;
    drawEvents(1, ges);
    const Event_PromptRequest others = othersPrompt(ges);
    EXPECT_TRUE(others.has_prompt());
    EXPECT_EQ(others.prompt().source_card_name(), std::string());
    EXPECT_EQ(others.prompt().source_card_id(), -1); // the proto's unset default
    EXPECT_EQ(others.prompt().text().find("Test Miracle"), std::string::npos);
    EXPECT_EQ(others.prompt().text().find("(R)"), std::string::npos);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->cardName, QStringLiteral("Test Miracle"));
}

// A draw from an effect can't interrupt the resolve: its miracle offer opens once the spell has finished.
TEST_F(MiracleTest, ADrawFromAnEffectIsOfferedAfterTheResolve)
{
    startGame();
    game->nextTurn();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr); // grants miracle {2} to instants and sorceries in hand
    Server_Card *drawn = onTop(QStringLiteral("Test Miracle"));
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the drawn card's miracle was not offered";
    EXPECT_TRUE(game->getPendingResolve()->miracle);
    EXPECT_EQ(game->getPendingResolve()->cardId, drawn->getId());
}

TEST_F(MiracleTest, PayingCastsItFromHandAtTheMiracleCost)
{
    startGame();
    drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Miracle");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), nullptr);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::HAND));
    EXPECT_EQ(previewCost(spell), QStringLiteral("R"));
    // Once it leaves the stack, a later cast of the same card is priced normally.
    CardToMove move;
    move.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *again = put(players[0], "Test Miracle", ZoneNames::STACK);
    ASSERT_NE(again, nullptr);
    EXPECT_NE(previewCost(again), QStringLiteral("R"));
}

TEST_F(MiracleTest, DecliningKeepsItInHand)
{
    startGame();
    Server_Card *card = drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), card);
    EXPECT_EQ(find(players[0], ZoneNames::STACK, "Test Miracle"), nullptr);
}

TEST_F(MiracleTest, AnUnansweredQuestionKeepsItInHand)
{
    startGame();
    Server_Card *card = drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    GameEventStorage ges;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), card);
}

TEST_F(MiracleTest, OnlyTheFirstCardDrawnThisTurnIsOffered)
{
    startGame();
    drawOnTopOfLibrary(QStringLiteral("Test Bear"));
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *card = onTop(QStringLiteral("Test Miracle"));
    ASSERT_NE(card, nullptr);
    draw(1);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), card);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, InABatchOnlyTheOldestCardCounts)
{
    startGame();
    game->nextTurn();
    onTop(QStringLiteral("Test Miracle"));
    onTop(QStringLiteral("Test Bear")); // now on top: drawn first
    draw(2);
    EXPECT_NE(find(players[0], ZoneNames::HAND, "Test Miracle"), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, ACardWithoutMiracleIsNotOffered)
{
    startGame();
    drawOnTopOfLibrary(QStringLiteral("Test Bolt"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, WithoutAutomationNothingIsAsked)
{
    startGame(false, false);
    drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, AHandStaticGrantsMiracleToInstantsDrawnFirst)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    Server_Card *card = drawOnTopOfLibrary(QStringLiteral("Test Bolt"));
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->miracle);
    EXPECT_EQ(pending->cardId, card->getId());
    ASSERT_EQ(answer(0), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Bolt");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(previewCost(spell), QStringLiteral("2"));
}

TEST_F(MiracleTest, TheGrantDoesNotReachCreatures)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Bear"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, AnOpponentsHistorianGrantsNothing)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Bolt"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
