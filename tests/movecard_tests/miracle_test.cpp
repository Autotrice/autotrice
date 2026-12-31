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
#include "game/undo_entries.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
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
    QStringList received;     ///< every game event container this player was sent
    QList<int> receivedSizes; ///< how many events each of them held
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        received << QString::fromStdString(item.DebugString());
        receivedSizes << item.event_list_size();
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
    {"piercer", "Name:Test Piercer\nManaCost:1 W U B\nTypes:Creature Wizard\nPT:2/4\n"
                "S:Mode$ Continuous | Affected$ Card.Enchantment+YouOwn | AffectedZone$ Hand | "
                "AddKeyword$ Miracle:ManaCost:4 | Description$ Each enchantment card in your hand has miracle.\n"},
    {"rack", "Name:Test Rack\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ Continuous | Affected$ Card.Instant+YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:2 | "
             "Description$ Each instant card in your hand has cycling {2}.\n"},
    {"windfall", "Name:Test Windfall\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1\n"},
    {"shrine", "Name:Test Shrine\nManaCost:5 W\nTypes:Enchantment\n"},
    {"call", "Name:Test Call\nManaCost:4 W W W\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\nAlternateMode:Modal\n\n"
             "ALTERNATE\n\nName:Test Skyclave\nManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ W\n"},
    {"split", "Name:Test Fire\nManaCost:1 R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\nAlternateMode:Split\n\n"
              "ALTERNATE\n\nName:Test Ice\nManaCost:1 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"aftermath", "Name:Test Dusk\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\nAlternateMode:Split\n\n"
                  "ALTERNATE\n\nName:Test Dawn\nManaCost:3 W\nTypes:Sorcery\nK:Aftermath\n"
                  "A:SP$ Draw | NumCards$ 1\n"},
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
    deck.addCard("Test Call", "main");
    deck.addCard("Test Piercer", "main");
    deck.addCard("Test Rack", "main");
    deck.addCard("Test Shrine", "main");
    deck.addCard("Test Windfall", "main");
    deck.addCard("Test Windfall", "main");
    deck.addCard("Test Unscripted", "main"); // no script: the server doesn't know its types
    deck.addCard("Test Fire // Test Ice", "main");
    deck.addCard("Test Dusk // Test Dawn", "main");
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
        keepAllOpeningHands(game);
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

    /// Moves @p name (through the hand) to the top of player @p who's library.
    Server_Card *onTop(const QString &name, int who = 0)
    {
        if (!find(players[who], ZoneNames::HAND, name)) {
            put(players[who], name, ZoneNames::HAND);
        }
        Server_Card *card = put(players[who], name, ZoneNames::DECK);
        EXPECT_NE(card, nullptr);
        EXPECT_EQ(zone(players[who], ZoneNames::DECK)->getCards().first(), card);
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

    /// The notices that name @p card or miracle, and who each is sent to.
    static QList<const GameEventStorageItem *> miracleNotices(const GameEventStorage &ges, const std::string &card)
    {
        QList<const GameEventStorageItem *> found;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.card_name() == card || notice.reason().find("miracle") != std::string::npos) {
                found.append(item);
            }
        }
        return found;
    }

    /// One notice about @p card, for player 0 only.
    void expectOnlyTheDrawerIsTold(const GameEventStorage &ges, const std::string &card)
    {
        const auto notices = miracleNotices(ges, card);
        ASSERT_EQ(notices.size(), 1);
        const auto &notice = notices.first()->getGameEvent().GetExtension(Event_GameLogNotice::ext);
        EXPECT_EQ(notice.card_name(), card);
        EXPECT_NE(notice.reason().find("by hand"), std::string::npos);
        EXPECT_TRUE(notices.first()->getRecipients().testFlag(GameEventStorageItem::SendToPrivate));
        EXPECT_FALSE(notices.first()->getRecipients().testFlag(GameEventStorageItem::SendToOthers));
        EXPECT_EQ(notices.first()->getPrivatePlayerId(), players[0]->getPlayerId());
        EXPECT_TRUE(notices.first()->isAside()); // else it could split the others' events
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

    /// A whole command, with the recompute, step advance and undo entry that go with it.
    Response::ResponseCode run(int who, const GameCommand &command)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[who]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Passes turns until player 0's next turn has begun, its draw included.
    void passToPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            GameCommand pass;
            pass.MutableExtension(Command_NextTurn::ext);
            ASSERT_EQ(run(game->getActivePlayer(), pass), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    GameCommand answerCommand(int option) const
    {
        GameCommand command;
        auto *response = command.MutableExtension(Command_PromptResponse::ext);
        response->set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        response->add_option(option);
        return command;
    }

    void aHandDrawIsTheDrawersEntry();

    /// How many undo entries of the current turn are called @p label.
    int entriesNamed(const QString &label) const
    {
        int n = 0;
        for (int i = 0; i < game->resolveRecordCount(); ++i) {
            const ResolveRecord &entry = game->resolveRecordAt(i);
            n += entry.spellName == label && entry.turn == game->getTurnNumber() ? 1 : 0;
        }
        return n;
    }

    QStringList optionLabels() const
    {
        QStringList labels;
        if (const PendingResolve *pending = game->getPendingResolve()) {
            for (const PromptOption &option : pending->spec.options) {
                labels << option.label;
            }
        }
        return labels;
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

// #3104: a modal card cast through its miracle says which face it is, so no client takes the spell for its land.
TEST_F(MiracleTest, AModalCardIsCastAsItsSpellFace)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Call"));
    EXPECT_EQ(optionLabels(), QStringList({"Cast it for 2", "Keep it in hand"})); // the land can't be cast
    ASSERT_EQ(answer(0), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Call");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Call"));
    EXPECT_EQ(previewCost(spell), QStringLiteral("2"));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Call"), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, "Test Call"), nullptr);
}

TEST_F(MiracleTest, ACardWithOneFaceNamesNone)
{
    startGame();
    drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
    ASSERT_EQ(answer(0), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Miracle");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getActiveFace(), QString());
}

// #3105: a split card in hand has no single face, but both halves are instants, so the static reaches it.
TEST_F(MiracleTest, ASplitCardIsOfferedAsEitherHalf)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Fire // Test Ice"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->miracle);
    EXPECT_EQ(optionLabels(), QStringList({"Cast Test Fire for 2", "Cast Test Ice for 2", "Keep it in hand"}));
    ASSERT_EQ(answer(1), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Fire // Test Ice");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Ice"));
    EXPECT_EQ(previewCost(spell), QStringLiteral("2"));
}

TEST_F(MiracleTest, DecliningASplitCardKeepsItInHand)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    Server_Card *card = drawOnTopOfLibrary(QStringLiteral("Test Fire // Test Ice"));
    ASSERT_EQ(answer(2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Fire // Test Ice"), card);
}

TEST_F(MiracleTest, AnAftermathHalfIsNotOffered)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Dusk // Test Dawn"));
    EXPECT_EQ(optionLabels(), QStringList({"Cast it for 2", "Keep it in hand"}));
    ASSERT_EQ(answer(0), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Dusk // Test Dawn");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Dusk"));
}

TEST_F(MiracleTest, ASplitCardIsNotOfferedWithoutTheGrant)
{
    startGame();
    drawOnTopOfLibrary(QStringLiteral("Test Fire // Test Ice"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, ASplitCardDrawnSecondIsNotOffered)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Bear"));
    onTop(QStringLiteral("Test Fire // Test Ice"));
    draw(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MiracleTest, AnOpponentsHistorianDoesNotReachASplitCard)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Historian"), nullptr);
    drawOnTopOfLibrary(QStringLiteral("Test Fire // Test Ice"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// The kind and the number of options would say that the hidden card has two halves.
TEST_F(MiracleTest, OtherPlayersAreNotToldThatASplitCardWasDrawn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    game->nextTurn();
    onTop(QStringLiteral("Test Fire // Test Ice"));
    GameEventStorage ges;
    drawEvents(1, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest others = othersPrompt(ges);
    ASSERT_TRUE(others.has_prompt());
    EXPECT_EQ(others.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    EXPECT_EQ(others.prompt().total(), 2u);
    EXPECT_EQ(others.prompt().options_size(), 0);
}

// The draw the server makes as the turn begins, by commands from end to end: offered, cast, taken back, offered again.
TEST_F(MiracleTest, TheTurnDrawOffersASplitCardAndUndoBringsTheQuestionBack)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    onTop(QStringLiteral("Test Fire // Test Ice"));
    passToPlayerZero();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->miracle);
    ASSERT_EQ(run(0, answerCommand(0)), Response::RespOk);
    ASSERT_NE(find(players[0], ZoneNames::STACK, "Test Fire // Test Ice"), nullptr);
    // The answer can leave more than one entry (the held step advance has its own).
    for (int i = 0; i < 4 && find(players[0], ZoneNames::STACK, "Test Fire // Test Ice"); ++i) {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(run(0, undo), Response::RespOk);
    }
    Server_Card *back = find(players[0], ZoneNames::HAND, "Test Fire // Test Ice");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getActiveFace(), QString());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->miracle);
    ASSERT_EQ(run(0, answerCommand(1)), Response::RespOk);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Fire // Test Ice");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Ice"));
}

// The draw has an undo entry of its own, also when it asked about miracle: undoing past a declined question puts the
// card back on top of the library.
TEST_F(MiracleTest, UndoingPastADeclinedTurnDrawPutsTheCardBack)
{
    startGame();
    Server_Card *card = onTop(QStringLiteral("Test Miracle"));
    passToPlayerZero();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->miracle);
    ASSERT_NE(find(players[0], ZoneNames::HAND, "Test Miracle"), nullptr);
    const int bearsInHand = int(zone(players[0], ZoneNames::HAND)->getCards().size()) - 1;
    EXPECT_EQ(entriesNamed(QStringLiteral("Turn draw")), 1);
    ASSERT_EQ(run(0, answerCommand(1)), Response::RespOk); // decline
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), card);

    for (int i = 0; i < 4 && find(players[0], ZoneNames::HAND, "Test Miracle"); ++i) {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(run(0, undo), Response::RespOk) << "undo " << i;
    }
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Test Miracle"), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Miracle"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), bearsInHand);
}

// A draw by hand that asks about miracle is one entry of the player who drew, on their own turn and on another's. It is
// not the server's: an opponent needs their approval to take it back.
void MiracleTest::aHandDrawIsTheDrawersEntry()
{
    onTop(QStringLiteral("Test Miracle"));
    const int inHand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    const int entries = game->nextUndoEntryId();
    GameCommand drawing;
    drawing.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(run(0, drawing), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->getPendingResolve()->miracle);
    ASSERT_EQ(game->nextUndoEntryId(), entries + 1);
    EXPECT_EQ(game->lastUndoEntry().spellName, QStringLiteral("Draw"));
    EXPECT_EQ(game->lastUndoEntry().casterPlayerId, players[0]->getPlayerId());
    EXPECT_TRUE(undoentries::needsApprovalFrom(game->lastUndoEntry(), players[1]->getPlayerId()));

    ASSERT_EQ(run(0, answerCommand(1)), Response::RespOk); // decline
    for (int i = 0; i < 4 && find(players[0], ZoneNames::HAND, "Test Miracle"); ++i) {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(run(0, undo), Response::RespOk) << "undo " << i;
    }
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Miracle"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), inHand);
}

TEST_F(MiracleTest, ADrawByHandOnYourTurnThatAsksIsYourEntry)
{
    startGame();
    constexpr int upkeep = 1;
    GameCommand stops;
    stops.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(1U << upkeep);
    ASSERT_EQ(run(0, stops), Response::RespOk);
    passToPlayerZero();
    ASSERT_EQ(game->getActivePhase(), upkeep); // before the turn draw
    aHandDrawIsTheDrawersEntry();
}

TEST_F(MiracleTest, ADrawByHandOnAnotherTurnThatAsksIsYourEntry)
{
    startGame();
    passToPlayerZero();
    GameCommand pass;
    pass.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(run(0, pass), Response::RespOk);
    ASSERT_NE(game->getActivePlayer(), players[0]->getPlayerId());
    aHandDrawIsTheDrawersEntry();
}

// Aminatou, Veil Piercer: the cost is the card's own reduced by {4}, which the server can't read.
TEST_F(MiracleTest, AGrantedCostTheServerCantReadIsToldToTheDrawerOnly)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Piercer"), nullptr);
    game->nextTurn();
    onTop(QStringLiteral("Test Shrine"));
    uis[1]->received.clear();
    uis[2]->received.clear();
    uis[0]->received.clear();
    GameEventStorage ges;
    drawEvents(1, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectOnlyTheDrawerIsTold(ges, "Test Shrine");
    const QString shrineDraw = uis[1]->received.join(QLatin1Char('\n'));
    EXPECT_TRUE(uis[0]->received.join(QLatin1Char('\n')).contains(QLatin1String("miracle")));
    EXPECT_FALSE(shrineDraw.contains(QLatin1String("Test Shrine")));
    // What the others are sent is what they are sent for a card without miracle.
    game->nextTurn();
    onTop(QStringLiteral("Test Bear"));
    uis[1]->received.clear();
    GameEventStorage plain;
    drawEvents(1, plain);
    EXPECT_TRUE(miracleNotices(plain, "Test Bear").isEmpty());
    EXPECT_EQ(shrineDraw, uis[1]->received.join(QLatin1Char('\n')));
    EXPECT_FALSE(shrineDraw.isEmpty());
}

TEST_F(MiracleTest, ACardTheServerDoesntKnowIsToldToTheDrawerOnly)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Historian"), nullptr);
    game->nextTurn();
    onTop(QStringLiteral("Test Unscripted"));
    GameEventStorage ges;
    drawEvents(1, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectOnlyTheDrawerIsTold(ges, "Test Unscripted");
}

// An undecided grant of another keyword doesn't make it a miracle.
TEST_F(MiracleTest, AnUndecidedCyclingGrantSaysNothingAboutMiracle)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Rack"), nullptr);
    game->nextTurn();
    onTop(QStringLiteral("Test Unscripted"));
    GameEventStorage ges;
    drawEvents(1, ges);
    EXPECT_TRUE(miracleNotices(ges, "Test Unscripted").isEmpty());
}

TEST_F(MiracleTest, ADrawFromAnEffectTellsTheDrawerAfterTheResolve)
{
    startGame();
    game->nextTurn();
    ASSERT_NE(put(players[0], "Test Piercer"), nullptr);
    onTop(QStringLiteral("Test Shrine"));
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::HAND, "Test Shrine"), nullptr);
    expectOnlyTheDrawerIsTold(ges, "Test Shrine");
}

// Everyone draws from one effect, and player 0 isn't the last to: the others get as many messages, each with as many
// events, as when player 0 draws a card without miracle.
TEST_F(MiracleTest, WhenEveryoneDrawsTheOthersMessagesDontShowTheNotice)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Piercer"), nullptr);
    QList<int> sizes[2][3];
    const char *const drawn[] = {"Test Shrine", "Test Bear"};
    for (int round = 0; round < 2; ++round) {
        do {
            game->nextTurn();
        } while (game->getActivePlayer() != players[2]->getPlayerId());
        onTop(QString::fromLatin1(drawn[round]));
        onTop(QStringLiteral("Test Bear"), 1);
        onTop(QStringLiteral("Test Bear"), 2);
        Server_Card *spell = put(players[0], "Test Windfall", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        for (auto *ui : uis) {
            ui->received.clear();
            ui->receivedSizes.clear();
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ges.sendToGame(game);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        for (int i = 0; i < 3; ++i) {
            sizes[round][i] = uis[i]->receivedSizes;
        }
        if (round == 0) {
            expectOnlyTheDrawerIsTold(ges, "Test Shrine");
            EXPECT_TRUE(uis[0]->received.join(QLatin1Char('\n')).contains(QLatin1String("miracle")));
            for (int i = 1; i < 3; ++i) {
                const QString all = uis[i]->received.join(QLatin1Char('\n'));
                EXPECT_FALSE(all.contains(QLatin1String("miracle")));
                EXPECT_FALSE(all.contains(QLatin1String("Test Shrine")));
            }
        } else {
            EXPECT_TRUE(miracleNotices(ges, "Test Bear").isEmpty());
        }
    }
    EXPECT_FALSE(sizes[0][1].isEmpty());
    EXPECT_EQ(sizes[0][1], sizes[1][1]);
    EXPECT_EQ(sizes[0][2], sizes[1][2]);
    EXPECT_EQ(sizes[0][0].size(), sizes[1][0].size() + 1); // the notice, in a message of its own
}

} // namespace
