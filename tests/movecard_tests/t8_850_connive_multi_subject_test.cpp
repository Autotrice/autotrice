/** @file t8_850_connive_multi_subject_test.cpp
 *  @brief Connive over several subjects (`Defined$ Convoked`): each subject draws, discards and counters in turn.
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
    {"scheme", "Name:Test Scheme\nManaCost:2 B\nTypes:Instant\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
               "SubAbility$ DBConnive\nSVar:DBConnive:DB$ Connive | Defined$ Convoked\n"},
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
    deck.addCard("Test Scheme", "main");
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

class ConniveMultiTest : public ConniveNTest
{
protected:
    ResponseContainer rc{0};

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

    /// A Scheme on the stack that `subjects` convoked.
    Server_Card *convokedSpell(const QList<Server_Card *> &subjects)
    {
        Server_Card *spell = put(players[0], "Test Scheme", ZoneNames::STACK);
        QList<RememberedObject> objects;
        for (Server_Card *card : subjects) {
            RememberedObject o;
            o.card = card;
            o.cardId = card->getId();
            o.zone = ZoneNames::TABLE;
            o.zoneChanges = card->getZoneChanges();
            o.object = card;
            o.recorded = true;
            objects.append(o);
        }
        spell->setConvoked(subjects.size(), objects);
        return spell;
    }

    Response::ResponseCode undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }
};

/// Each convoking creature connives in turn: a draw, then a discard question, per creature; a nonland discard puts a
/// counter on that creature only. Undo restores hand, library, graveyard and counters.
TEST_F(ConniveMultiTest, EachConvokingCreatureConnivesInTurn)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear");
    Server_Card *ogreB = put(players[0], "Test Ogre");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *ogreHand = put(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *spell = convokedSpell({bearA, ogreB});
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const QSet<int> graveBefore = idsIn(players[0], ZoneNames::GRAVE);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *first = game->getPendingResolve();
    ASSERT_NE(first, nullptr) << "the first creature asks its discard";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
    ASSERT_TRUE(answerPendingIds(first, players[0], rc, {forest->getId()}));
    EXPECT_EQ(plusCounters(bearA), 0) << "a land gives no counter";

    const PendingResolve *second = game->getPendingResolve();
    ASSERT_NE(second, nullptr) << "the second creature asks its discard";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 2) << "it drew its own card";
    ASSERT_TRUE(answerPendingIds(second, players[0], rc, {ogreHand->getId()}));

    EXPECT_EQ(plusCounters(bearA), 0);
    EXPECT_EQ(plusCounters(ogreB), 1) << "the nonland discard counters the second creature";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore.size()) << "drew two, discarded two";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(idsIn(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(plusCounters(bearA), 0);
    EXPECT_EQ(plusCounters(ogreB), 0);
}

/// One convoking creature is the old single-subject connive.
TEST_F(ConniveMultiTest, OneConvokingCreatureConnivesOnce)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre");
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = convokedSpell({ogre});
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
    ASSERT_GT(pending->spec.options.size(), 0);
    ASSERT_TRUE(answerPendingIds(pending, players[0], rc, {pending->spec.options[0].cardId}));
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one creature, one question";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
}

/// A draw replacement changes the hands several connives see: it stays manual and changes nothing.
TEST_F(ConniveMultiTest, SeveralCreaturesWithADrawReplacementStayManual)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear");
    Server_Card *ogreB = put(players[0], "Test Ogre");
    put(players[0], "Test Dig Body");
    Server_Card *spell = convokedSpell({bearA, ogreB});
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();

    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(plusCounters(bearA) + plusCounters(ogreB), 0);
}

/// Nobody convoked (or every convoker left): the connive has no subject and does nothing; the chain is not refused.
TEST_F(ConniveMultiTest, NoConvokingCreatureConnivesNobody)
{
    startGame();
    put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = convokedSpell({});
    const QSet<int> handBefore = idsIn(players[0], ZoneNames::HAND);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int life = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1) << "the earlier link still ran";
    EXPECT_EQ(idsIn(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

} // namespace
