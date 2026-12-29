/** @file connive_n_test.cpp
 *  @brief Connive N and draw-before-discard: Connive N and draw-before-discard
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"connive2", "Name:Test Connive Two\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl | "
                 "ConniveNum$ 2\n"},
    {"connive1", "Name:Test Connive One\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl\n"},
    {"chain", "Name:Test Connive Chain\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl | "
              "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"drawbody", "Name:Test Draw Body\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                 "SVar:Body:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"digbody", "Name:Test Dig Body\nManaCost:1 U\nTypes:Enchantment\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                "SVar:Body:DB$ Dig | DigNum$ 2 | ChangeNum$ All | ChangeValid$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Dig Body", "main");
    deck.addCard("Test Draw Body", "main");
    deck.addCard("Test Connive Chain", "main");
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Connive Two", "main");
        deck.addCard("Test Connive One", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConniveNTest : public ::testing::Test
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
};

static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
{
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
    }
    return request;
}

/// Answers the open question choosing the options that offer the cards with @p ids.
bool answerPendingIds(const PendingResolve *pending,
                      Server_Player *player,
                      ResponseContainer &rc,
                      const QList<int> &ids)
{
    if (!pending) {
        ADD_FAILURE() << "no question is open";
        return false;
    }
    Command_PromptResponse response;
    response.set_prompt_id(pending->promptId);
    for (int id : ids) {
        bool found = false;
        for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
            if (pending->spec.options[i].cardId == id) {
                response.add_option(i);
                found = true;
            }
        }
        if (!found) {
            ADD_FAILURE() << "no option for card " << id;
            return false;
        }
    }
    GameEventStorage next;
    return player->cmdPromptResponse(response, rc, next) == Response::RespOk;
}

class ConniveNFlowTest : public ConniveNTest
{
protected:
    ResponseContainer rc{0};

    Server_Card *startWithBear()
    {
        startGame();
        return put(players[0], "Test Bear");
    }

    Server_Card *stackSpell(const char *name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        Server_Card *bear = zone(players[0], ZoneNames::TABLE)->getCards().first();
        Command_CreateArrow cmd;
        cmd.set_start_player_id(0);
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(0);
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(bear->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    /// Answers the prompt in @p ges choosing the options labelled @p labels.
    bool answer(const GameEventStorage &ges, const QStringList &labels)
    {
        const Event_PromptRequest request = lastPrompt(ges);
        Command_PromptResponse response;
        response.set_prompt_id(request.prompt().prompt_id());
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (QString::fromStdString(request.prompt().options(i).label()) == label) {
                    response.add_option(i);
                    found = true;
                    break;
                }
            }
            if (!found) {
                ADD_FAILURE() << "no option " << label.toStdString();
                return false;
            }
        }
        GameCommand command;
        *command.MutableExtension(Command_PromptResponse::ext) = response;
        GameEventStorage next;
        return players[0]->processGameCommand(command, rc, next) == Response::RespOk;
    }

    int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    static QSet<int> idsIn(Server_Player *player, const char *name)
    {
        QSet<int> ids;
        for (const Server_Card *c : player->getZones().value(name)->getCards()) {
            ids.insert(c->getId());
        }
        return ids;
    }

    static int nonlandIn(Server_Player *player, const char *name, const QSet<int> &except = {})
    {
        int n = 0;
        for (const Server_Card *c : player->getZones().value(name)->getCards()) {
            if (!except.contains(c->getId()) && c->getName() != "Forest" && !c->getName().startsWith("Test Connive")) {
                ++n;
            }
        }
        return n;
    }

    /// The question a paused resolve asks now (not in the resolve's own events), or null.
    const PendingResolve *pendingQuestion() const
    {
        return game->getPendingResolve();
    }

    /// Answers the open question with the options labelled @p labels.
    bool answerPending(const QStringList &labels)
    {
        const PendingResolve *pending = pendingQuestion();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return false;
        }
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
                if (pending->spec.options[i].label == label) {
                    response.add_option(i);
                    found = true;
                }
            }
            if (!found) {
                ADD_FAILURE() << "no option " << label.toStdString();
                return false;
            }
        }
        GameEventStorage next;
        return players[0]->cmdPromptResponse(response, rc, next) == Response::RespOk;
    }

    Response::ResponseCode undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }
};

/// P1b: connive 2 draws first, then asks the discard against the real hand (the two drawn cards included). One
/// counter per nonland card; undo puts it all back.
TEST_F(ConniveNFlowTest, ConniveTwoDiscardingHandCardsCountsNonlands)
{
    Server_Card *bear = startWithBear();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = pendingQuestion();
    ASSERT_NE(pending, nullptr) << "the discard is asked after the draw";
    EXPECT_EQ(pending->spec.min, 2);
    EXPECT_EQ(pending->spec.max, 2);
    EXPECT_EQ(pending->spec.options.size(), handBefore.size() + 2) << "the hand and both drawn cards, no blind slots";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 2) << "the draw already happened";
    ASSERT_TRUE(answerPendingIds(pending, players[0], rc, {forest->getId(), ogre->getId()}));

    EXPECT_EQ(plusCounters(bear), 1) << "the Forest gives none, the Ogre one";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore.size()) << "drew two, discarded two";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// Both drawn cards can be the discards; they are real hand cards by then, so the hand is untouched.
TEST_F(ConniveNFlowTest, ConniveTwoCanDiscardBothDrawnCards)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    QList<int> drawn;
    for (int id : idsIn(players[0], ZoneNames::HAND)) {
        if (!handBefore.contains(id)) {
            drawn.append(id);
        }
    }
    ASSERT_EQ(drawn.size(), 2);
    ASSERT_TRUE(answerPendingIds(pendingQuestion(), players[0], rc, drawn));

    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore) << "only the drawn cards left";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore.size() + 3) << "spell and two";
    EXPECT_EQ(plusCounters(bear), nonlandIn(players[0], ZoneNames::GRAVE, graveBefore));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// A drawn card and a hand card together.
TEST_F(ConniveNFlowTest, ConniveTwoMixesHandAndDrawnCard)
{
    Server_Card *bear = startWithBear();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int handCount = handBefore.size();
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int drawnId = -1;
    for (int id : idsIn(players[0], ZoneNames::HAND)) {
        if (!handBefore.contains(id)) {
            drawnId = id;
            break;
        }
    }
    ASSERT_NE(drawnId, -1);
    ASSERT_TRUE(answerPendingIds(pendingQuestion(), players[0], rc, {forest->getId(), drawnId}));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handCount);
    EXPECT_EQ(forest->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(plusCounters(bear), nonlandIn(players[0], ZoneNames::GRAVE, graveBefore));
}

/// An empty hand leaves only the drawn cards, so nothing is chosen and both go.
TEST_F(ConniveNFlowTest, ConniveTwoWithEmptyHandAsksNothing)
{
    Server_Card *bear = startWithBear();
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingQuestion(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(plusCounters(bear), nonlandIn(players[0], ZoneNames::GRAVE, graveBefore));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// Connive N with fewer than N cards in the library stays manual and changes nothing.
TEST_F(ConniveNFlowTest, ConniveTwoWithAOneCardLibraryStaysManual)
{
    Server_Card *bear = startWithBear();
    Server_Card *spell = stackSpell("Test Connive Two");
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    while (deck->getCards().size() > 1) {
        const QList<Server_Card *> cards = deck->getCards();
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    }
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(lastPrompt(ges).prompt().options_size(), 0);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(deck->getCards().size(), 1);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// P1b: a plain connive draws first, so the card drawn is an ordinary hand option and can be the one discarded.
TEST_F(ConniveNFlowTest, PlainConniveCanDiscardTheDrawnCard)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive One");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = pendingQuestion();
    ASSERT_NE(pending, nullptr);
    for (const auto &option : pending->spec.options) {
        EXPECT_NE(option.label, QStringLiteral("The card you draw")) << "no blind slot";
    }
    int drawnId = -1;
    for (int id : idsIn(players[0], ZoneNames::HAND)) {
        if (!handBefore.contains(id)) {
            drawnId = id;
        }
    }
    ASSERT_NE(drawnId, -1);
    ASSERT_TRUE(answerPendingIds(pending, players[0], rc, {drawnId}));
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), nonlandIn(players[0], ZoneNames::GRAVE, graveBefore));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// CY3: a Dig body replaces the connive's draw. The discard is asked afterwards, against the hand the body left, and
/// undo of the whole resolve restores hand, library and counter.
TEST_F(ConniveNFlowTest, ReplacedDrawAsksTheDiscardAgainstTheLiveHand)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Dig Body");
    put(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive One");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    QList<int> libraryBefore;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        libraryBefore.append(c->getId());
    }
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = pendingQuestion();
    ASSERT_NE(pending, nullptr) << "the discard is asked";
    EXPECT_EQ(pending->spec.min, 1);
    EXPECT_EQ(pending->spec.max, 1);
    const QSet<int> handNow = idsIn(players[0], ZoneNames::HAND);
    EXPECT_GT(handNow.size(), handBefore.size()) << "the Dig body already put creatures into the hand";
    EXPECT_EQ(pending->spec.options.size(), handNow.size()) << "every live hand card is offered, no unseen draw";
    for (const auto &option : pending->spec.options) {
        EXPECT_NE(option.label, QStringLiteral("The card you draw"));
    }
    ASSERT_TRUE(answerPending({"Test Ogre"}));
    EXPECT_EQ(plusCounters(bear), 1);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND).size(), handNow.size() - 1);
    EXPECT_GT(idsIn(players[0], ZoneNames::GRAVE).size(), graveBefore.size());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
    QList<int> libraryAfter;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        libraryAfter.append(c->getId());
    }
    EXPECT_EQ(libraryAfter, libraryBefore);
}

/// CY3: connive 2 with a replaced draw discards two cards from the live hand, one counter per nonland card.
TEST_F(ConniveNFlowTest, ConniveTwoWithAReplacedDrawDiscardsTwoFromTheLiveHand)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Draw Body");
    put(players[0], "Test Ogre", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = pendingQuestion();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.min, 2);
    EXPECT_EQ(pending->spec.max, 2);
    ASSERT_TRUE(answerPending({"Forest", "Test Ogre"}));
    EXPECT_EQ(plusCounters(bear), 1) << "the Forest gives none, the Ogre one";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
}

/// CY3: connive 2 with a Dig body replacing both draws: the body runs twice, and the discard is asked afterwards
/// against the hand both runs left. Undo of the whole resolve restores hand, library and counter.
TEST_F(ConniveNFlowTest, ConniveTwoWithADigBodyTwiceDiscardsTwoFromTheLiveHand)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Dig Body");
    put(players[0], "Test Ogre", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = stackSpell("Test Connive Two");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    QList<int> libraryBefore;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        libraryBefore.append(c->getId());
    }

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = pendingQuestion();
    ASSERT_NE(pending, nullptr) << "the discard is asked";
    EXPECT_EQ(pending->spec.min, 2);
    EXPECT_EQ(pending->spec.max, 2);
    const QSet<int> handNow = idsIn(players[0], ZoneNames::HAND);
    EXPECT_GT(handNow.size(), handBefore.size() + 1) << "both Dig runs put creatures into the hand";
    EXPECT_EQ(pending->spec.options.size(), handNow.size());
    ASSERT_TRUE(answerPending({"Forest", "Test Ogre"}));
    EXPECT_EQ(plusCounters(bear), 1) << "the Forest gives none, the Ogre one";
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND).size(), handNow.size() - 2);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(plusCounters(bear), 0);
    QList<int> libraryAfter;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        libraryAfter.append(c->getId());
    }
    EXPECT_EQ(libraryAfter, libraryBefore);
}

/// CY3: a chain that cannot pause after the connive (another link follows) refuses and changes nothing.
TEST_F(ConniveNFlowTest, ReplacedDrawInAChainThatCannotPauseStaysManual)
{
    Server_Card *bear = startWithBear();
    put(players[0], "Test Dig Body");
    Server_Card *spell = stackSpell("Test Connive Chain");
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int life = players[0]->getLifeTotal();

    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(pendingQuestion(), nullptr);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

} // namespace
