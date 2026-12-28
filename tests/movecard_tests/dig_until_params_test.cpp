/** @file dig_until_params_test.cpp
 *  @brief DigUntil ImprintFound, NoMoveRevealed and OptionalFoundMove: DigUntil ImprintFound, NoMoveRevealed and
 * OptionalFoundMove Uses made-up scripts only.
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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"nomove", "Name:Test NoMove\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ DigUntil | Valid$ Card.Land | NoMoveRevealed$ True | RememberFound$ True\n"},
    {"nomovehand", "Name:Test NoMove Hand\nManaCost:G\nTypes:Sorcery\n"
                   "A:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Hand | NoMoveRevealed$ True\n"},
    {"optional", "Name:Test Optional\nManaCost:G\nTypes:Sorcery\n"
                 "A:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Hand | RevealedDestination$ Graveyard | "
                 "OptionalFoundMove$ True\n"},
    {"imprinter", "Name:Test Imprinter\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                  "A:AB$ DigUntil | Cost$ T | Valid$ Card.Land | FoundDestination$ Exile | RevealedDestination$ "
                  "Graveyard | ImprintFound$ True\n"},
    {"topone", "Name:Test Top One\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ DigUntil | Valid$ Card.Land | RevealedDestination$ Library | RevealedLibraryPosition$ 0\n"},
    {"topmany", "Name:Test Top Many\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ DigUntil | Valid$ Card.Land | RevealedDestination$ Library | RevealedLibraryPosition$ 0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test NoMove", "Test NoMove Hand", "Test Optional", "Test Imprinter", "Test Top One", "Test Top Many"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigUntilParamsTest : public ::testing::Test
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

TEST_F(DigUntilParamsTest, NoMoveRevealedLeavesEveryCardInTheLibraryAndRemembersTheFoundOne)
{
    startGame();
    Server_Card *spell = put(players[0], "Test NoMove", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // no bottom order is asked: nothing moves
    EXPECT_EQ(library(players[0]), before);
    const QString notice = noticeText(ges);
    EXPECT_TRUE(notice.contains(QStringLiteral("revealed 4"))) << notice.toStdString();
    EXPECT_TRUE(notice.contains(QStringLiteral("found Test Forest"))) << notice.toStdString();
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigUntilParamsTest, NoMoveRevealedStillMovesTheFoundCardToItsDestination)
{
    startGame();
    Server_Card *spell = put(players[0], "Test NoMove Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(before[2]), nullptr);
    QList<int> expected = before;
    expected.removeAt(2); // the two bears above it stay on top
    EXPECT_EQ(library(players[0]), expected);
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(before[2]), nullptr);
}

TEST_F(DigUntilParamsTest, OptionalFoundMoveAcceptedMovesTheCardAndTheRestGoesToTheGraveyard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Optional", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(0); // yes
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(before[2]), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[1]), nullptr);
}

TEST_F(DigUntilParamsTest, OptionalFoundMoveDeclinedSendsTheFoundCardWithTheRest)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Optional", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(1); // no
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(before[2]), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(before[i]), nullptr) << i;
    }
    EXPECT_EQ(undoResolve(players[0], done), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigUntilParamsTest, ImprintFoundKeepsTheFoundCardOnTheSourcePermanent)
{
    startGame();
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    Server_Card *source = put(players[0], "Test Imprinter", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    GameEventStorage actGes;
    Command_ActivateAbility act;
    act.set_card_id(source->getId());
    act.set_ability_index(0);
    ResponseContainer arc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(act, arc, actGes), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.last(), ges), Response::RespOk);
    ASSERT_EQ(source->getImprintedCards().size(), 1);
    EXPECT_EQ(source->getImprintedCards().first()->getName(), QStringLiteral("Test Forest"));
    EXPECT_EQ(source->getImprintedCards().first()->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
}

TEST_F(DigUntilParamsTest, RevealedTopWithOneRestCardLeavesItOnTop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Top One", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 1);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // one rest card needs no order
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(before[1]), nullptr);
    QList<int> expected = before;
    expected.removeAt(1); // the bear above the found forest stays on top
    EXPECT_EQ(library(players[0]), expected);
    EXPECT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(before[1]), nullptr);
}

TEST_F(DigUntilParamsTest, RevealedTopWithSeveralRestCardsKeepsTheChosenOrderOnTop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Top Many", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(2);
    cmd.add_option(0);
    cmd.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(before[3]), nullptr);
    // The options are the rest in reveal order; the first of the answer is the topmost card.
    QList<int> expected = before.mid(4);
    expected.prepend(before[1]);
    expected.prepend(before[0]);
    expected.prepend(before[2]);
    EXPECT_EQ(library(players[0]), expected);
    EXPECT_EQ(undoResolve(players[0], done), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigUntilParamsTest, RevealedTopUndoRefusedOnceTheTopOfTheLibraryChanges)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Top One", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    forestAt(players[0], 1);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The rest is checked at the top: moving the bottom card there changes what an undo would overwrite.
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(int(deck->getCards().size()) - 1);
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, deck, {&move}, deck, 0, 0), Response::RespOk);
    EXPECT_NE(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_NE(library(players[0]).first(), before[0]);
}

} // namespace
