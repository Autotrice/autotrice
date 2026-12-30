/** @file t6u_library_hand_test.cpp
 *  @brief u-library-hand: Dig / DigUntil parameters and amounts the server resolves.
 *
 *  Dig FromBottom$, DestZone2Optional$ and ExileWithCounters$, a DigNum$ read from an SVar, the Surveil default
 *  amount, and DigUntil MinTotalCMC$, MaxRevealed$, NoMoveFound$, NoneFound* and ShuffleCondition$. Made-up scripts
 *  only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"big", "Name:Test Big\nManaCost:5\nTypes:Sorcery\n"},
    {"mincmc", "Name:Test Min CMC\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ DigUntil | Defined$ You | Valid$ Card | FoundDestination$ Exile | RevealedDestination$ Exile | "
               "MinTotalCMC$ 4\n"},
    {"maxrev", "Name:Test Max Rev\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ DigUntil | Defined$ You | Valid$ Card.Artifact | MaxRevealed$ 2 | FoundDestination$ Hand | "
               "RevealedDestination$ Graveyard\n"},
    {"nomovefound", "Name:Test NoMove Found\nManaCost:G\nTypes:Sorcery\n"
                    "A:SP$ DigUntil | Defined$ You | Valid$ Card.Land | NoMoveFound$ True | FoundDestination$ "
                    "Library | FoundLibraryPosition$ 0 | RevealedDestination$ Graveyard\n"},
    {"nonefound", "Name:Test None Found\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ DigUntil | Defined$ You | Valid$ Card.Artifact | MaxRevealed$ 3 | FoundDestination$ Hand | "
                  "RevealedDestination$ Graveyard | NoneFoundDestination$ Library | NoneFoundLibraryPosition$ 0\n"},
    {"shufflefound", "Name:Test Shuffle Found\nManaCost:G\nTypes:Sorcery\n"
                     "A:SP$ DigUntil | Defined$ You | Valid$ Card.Land | FoundDestination$ Hand | "
                     "RevealedDestination$ Graveyard | Shuffle$ True | ShuffleCondition$ NoneFound\n"},
    {"shufflenone", "Name:Test Shuffle None\nManaCost:G\nTypes:Sorcery\n"
                    "A:SP$ DigUntil | Defined$ You | Valid$ Card.Artifact | FoundDestination$ Hand | "
                    "RevealedDestination$ Graveyard | Shuffle$ True | ShuffleCondition$ NoneFound\n"},
    {"frombottom", "Name:Test From Bottom\nManaCost:G\nTypes:Sorcery\n"
                   "A:SP$ Dig | DigNum$ 2 | ChangeNum$ All | FromBottom$ True | DestinationZone$ Exile\n"},
    {"destopt", "Name:Test Dest Opt\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Creature | DestinationZone$ "
                "Hand | DestinationZone2$ Graveyard | DestZone2Optional$ True\n"},
    {"exilecounters", "Name:Test Exile Counters\nManaCost:G\nTypes:Sorcery\n"
                      "A:SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | ExileWithCounters$ "
                      "TESTMARK\n"},
    {"dignum", "Name:Test Dig Num\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Hand\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"surveil1", "Name:Test Surveil\nManaCost:G\nTypes:Sorcery\nA:SP$ Surveil\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Big", "Test Min CMC", "Test Max Rev", "Test NoMove Found", "Test None Found",
                             "Test Shuffle Found", "Test Shuffle None", "Test From Bottom", "Test Dest Opt",
                             "Test Exile Counters", "Test Dig Num", "Test Surveil"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T6uLibraryHandTest : public ::testing::Test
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

    /// Moves the first @p name of the library to the top and returns it.
    static Server_Card *toTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return deck->getCards().first();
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Answers the pending prompt with @p option.
    Response::ResponseCode answer(int option, GameEventStorage &ges)
    {
        if (!game->getPendingResolve()) {
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve()->promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
};

/// Puts the first Test Forest of the library at @p index (the cards above it are never lands).
void forestAt(Server_Player *player, int index)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    for (int tries = 0; tries < 20; ++tries) {
        int first = -1;
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Test Forest")) {
                first = i;
                break;
            }
        }
        ASSERT_GE(first, 0);
        if (first == index) {
            return;
        }
        CardToMove move;
        move.set_card_id(first);
        GameEventStorage ges;
        const int target = first > index ? index : int(cards.size()) - 1;
        ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, target, 0), Response::RespOk);
        if (first > index) {
            return;
        }
    }
}

QList<int> library(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

// MinTotalCMC$ keeps revealing until the revealed cards' total mana value reaches the given number.
TEST_F(T6uLibraryHandTest, DigUntilMinTotalCmcRevealsUntilTheTotalIsReached)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Min CMC", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *big = toTop(players[0], "Test Big"); // 5 mana
    ASSERT_NE(big, nullptr);
    Server_Card *bear = toTop(players[0], "Test Bear"); // 2 mana, on top of the big one
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(bear->getId()), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(big->getId()), nullptr);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("revealed 2"))) << noticeText(ges).toStdString();
}

// MaxRevealed$ stops the reveal at the cap even when nothing matched.
TEST_F(T6uLibraryHandTest, DigUntilMaxRevealedStopsAtTheCap)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Max Rev", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(library(players[0]).size(), before.size() - 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(before[0]), nullptr) << "nothing matched: no card to hand";
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[1]), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(before[2]), nullptr) << "only the cap's cards move";
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

// NoMoveFound$: the found card stays in the library, the rest still moves.
TEST_F(T6uLibraryHandTest, DigUntilNoMoveFoundKeepsTheFoundCardInTheLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test NoMove Found", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[1]), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(before[2]), nullptr) << "the found card stays";
    EXPECT_EQ(library(players[0]).first(), before[2]); // the found forest stays, now on top
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

// NoneFoundDestination$ / NoneFoundLibraryPosition$: when nothing matched the revealed cards go there instead.
TEST_F(T6uLibraryHandTest, DigUntilNoneFoundPutsTheRevealedCardsBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test None Found", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // the revealed cards are put back in an order
    const int options = int(game->getPendingResolve()->spec.options.size());
    EXPECT_EQ(options, 3);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    for (int i = 0; i < options; ++i) {
        cmd.add_option(i);
    }
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(before[0]), nullptr); // the spell itself is there
    EXPECT_EQ(library(players[0]), before);                                     // back on top in the same order
    EXPECT_EQ(undoResolve(players[0], done), Response::RespOk);
}

// ShuffleCondition$ NoneFound: a dig that found something shuffles nothing, so it can be undone.
TEST_F(T6uLibraryHandTest, DigUntilShuffleConditionFoundDoesNotShuffle)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Shuffle Found", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

// ShuffleCondition$ NoneFound: with no match the library is shuffled and the undo is refused.
TEST_F(T6uLibraryHandTest, DigUntilShuffleConditionNoneFoundShuffles)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Shuffle None", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(undoResolve(players[0], ges), Response::RespOk);
}

// FromBottom$ looks at the bottom cards, and the undo restores them at the bottom in order.
TEST_F(T6uLibraryHandTest, DigFromBottomExilesTheBottomCardsAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test From Bottom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    const int low = before[before.size() - 1];
    const int next = before[before.size() - 2];
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(low), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(next), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCard(before[0]), nullptr) << "the top card stays";
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

// DestZone2Optional$ asks; yes sends the rest to DestinationZone2$.
TEST_F(T6uLibraryHandTest, DigDestinationZone2OptionalAccepted)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dest Opt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *forest = toTop(players[0], "Test Forest"); // not a creature: the rest
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(0, done), Response::RespOk); // yes
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(forest->getId()), nullptr);
}

// DestZone2Optional$ declined leaves the rest in the library.
TEST_F(T6uLibraryHandTest, DigDestinationZone2OptionalDeclined)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dest Opt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_Card *forest = toTop(players[0], "Test Forest");
    ASSERT_NE(forest, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk); // no
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(forest->getId()), nullptr);
    EXPECT_EQ(library(players[0]), before); // declined: the revealed card stays on top
    EXPECT_EQ(library(players[0]).first(), forest->getId());
}

// ExileWithCounters$ puts the named counter on each exiled card.
TEST_F(T6uLibraryHandTest, DigExileWithCountersMarksTheExiledCard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Exile Counters", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCard(before[0]);
    ASSERT_NE(exiled, nullptr);
    bool marked = false;
    const QMap<int, int> counters = exiled->getCounters();
    for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
        if (exiled->getCounterType(it.key()).compare(QStringLiteral("TESTMARK"), Qt::CaseInsensitive) == 0 &&
            it.value() == 1) {
            marked = true;
        }
    }
    EXPECT_TRUE(marked);
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

// DigNum$ read from an SVar (Count$) at resolve.
TEST_F(T6uLibraryHandTest, DigNumFromSVarCountsAtResolve)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Dig Num", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2);
}

// Surveil without Amount$ is surveil 1.
TEST_F(T6uLibraryHandTest, SurveilWithoutAmountLooksAtOneCard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Surveil", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(0, done), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[0]), nullptr);
}

} // namespace
