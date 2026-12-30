/** @file dig_multiple_test.cpp
 *  @brief Tests for DigMultiple (one card of each listed kind) and DigUntil with a computed Amount$ (W22-13). Scripts
 *         are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"dryad", "Name:Test Dryad\nManaCost:1 G\nTypes:Land Creature Dryad\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Land Forest\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"limbo", "Name:Test Limbo\nManaCost:3 W\nTypes:Enchantment\n"
              "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
              "ReplaceWith$ Elsewhere\n"},
    {"dm", "Name:Test Dig Multi\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
           "Creature,Land | DestinationZone2$ Graveyard\n"},
    {"dmbottom", "Name:Test Dig Multi Bottom\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
                 "Creature,Land | Reveal$ True | RestRandomOrder$ True\n"},
    {"dmart", "Name:Test Dig Multi Artifact\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
              "Creature,Artifact | DestinationZone2$ Graveyard\n"},
    {"dmone", "Name:Test Dig Multi One\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 1 | ChangeValid$ "
              "Creature,Land | DestinationZone2$ Graveyard\n"},
    {"dmeach", "Name:Test Dig Multi Each\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
               "Creature,Land | DestinationZone2$ Graveyard | Defined$ Player\n"},
    {"dmopt", "Name:Test Dig Multi Optional\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
              "Creature,Land | DestinationZone2$ Graveyard | Optional$ True\n"},
    {"dmfield", "Name:Test Dig Multi Field\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
                "Creature,Artifact | DestinationZone$ Battlefield | DestinationZone2$ Graveyard\n"},
    {"digx", "Name:Test Dig X\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | Amount$ X | "
             "RevealedDestination$ Graveyard\nSVar:X:Number$2\n"},
    {"digzero", "Name:Test Dig Zero\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | Amount$ X | "
                "RevealedDestination$ Graveyard | SubAbility$ DBDraw\nSVar:X:Number$2/Minus.2\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    // The top four cards after a spell is cast: a land creature, a creature, a land and an artifact.
    for (const char *name : {"Test Dryad", "Test Bear", "Test Forest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Rock", "main");
    }
    for (const char *name : {"Test Dig Multi", "Test Dig Multi Bottom", "Test Dig Multi Artifact", "Test Dig Multi One",
                             "Test Dig Multi Each", "Test Dig Multi Optional", "Test Dig Multi Field", "Test Dig X",
                             "Test Dig Zero", "Test Limbo"}) {
        deck.addCard(name, "main");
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

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class DigMultipleTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Puts the named cards on top of the library, in that order (the library is shuffled when the game starts).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    if (j != i) {
                        CardToMove move;
                        move.set_card_id(j);
                        GameEventStorage ges;
                        ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
                    }
                    break;
                }
            }
        }
    }

    static void arrangeStandard(Server_Player *player)
    {
        arrange(player, {"Test Dryad", "Test Bear", "Test Forest", "Test Rock"});
    }

    static Server_Card *putTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                return table->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void trimLibraryTo(Server_Player *player, int size)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        while (deck->getCards().size() > size) {
            CardToMove move;
            move.set_card_id(size);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, exile, 0, 0), Response::RespOk);
        }
    }
};

TEST_F(DigMultipleTest, TakesOneCardForEachKindAndSendsTheRestToTheGraveyard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]); // Dryad (creature land), Bear, Forest, Rock, ...
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Without Optional$ they take as many as possible: two cards, of different kinds. The Rock is no option.
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().min(), 2u);
    EXPECT_EQ(pick.prompt().max(), 2u);
    EXPECT_EQ(pick.prompt().options_size(), 3);
    // The Dryad is a creature and a land, but it fills only one kind: with the Bear it is the land.
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    EXPECT_NE(hand->getCard(before[0]), nullptr);
    EXPECT_NE(hand->getCard(before[1]), nullptr);
    EXPECT_NE(grave->getCard(before[2]), nullptr);
    EXPECT_NE(grave->getCard(before[3]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(4));
    // The cards taken are named to the table; the rest are not (nothing said "reveal").
    const QList<Event_GameLogNotice> notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_FALSE(notices.isEmpty());
    const QString reason = QString::fromStdString(notices.last().reason());
    EXPECT_TRUE(reason.contains(QStringLiteral("revealed Test Dryad, Test Bear"))) << reason.toStdString();
    EXPECT_FALSE(reason.contains(QStringLiteral("Test Forest"))) << reason.toStdString();
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // an opponent is told nothing of the options
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(hand->getCard(before[0]), nullptr);
    EXPECT_EQ(grave->getCard(before[2]), nullptr);
}

TEST_F(DigMultipleTest, OptionalLetsThePlayerTakeNone)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Optional");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().min(), 0u) << "Optional$: may take none";
    EXPECT_EQ(pick.prompt().max(), 2u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {}, done), Response::RespOk);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(hand->getCard(before[i]), nullptr) << "nothing was taken";
        EXPECT_NE(grave->getCard(before[i]), nullptr) << "the rest still went to the graveyard";
    }
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, TwoCardsOfTheSameKindAreRefusedAndNothingMoves)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Artifact"); // Creature,Artifact: Dryad and Bear are creatures
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().min(), 2u);
    EXPECT_EQ(pick.prompt().options_size(), 3); // Dryad, Bear, Rock
    GameEventStorage done;
    (void)answer(players[0], pick.prompt().prompt_id(), {0, 1}, done); // two creatures
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 0);
    // A creature and the artifact is fine.
    Server_Card *second = cast(players[1], "Test Dig Multi Artifact");
    arrangeStandard(players[1]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[1], second, ges2), Response::RespOk);
    GameEventStorage done2;
    ASSERT_EQ(answer(players[1], requestOf(ges2).prompt().prompt_id(), {1, 2}, done2), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 3); // Dryad, Forest and the spell
}

TEST_F(DigMultipleTest, OneCardThatFitsBothKindsFillsOnlyOneOfThem)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi One");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // the Dryad is the only card looked at and the only one that can be taken
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[0]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(1));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, ASmallLibraryLooksAtWhatIsThere)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi");
    arrangeStandard(players[0]);
    trimLibraryTo(players[0], 2); // the Dryad and the Bear
    const QList<int> before = library(players[0]);
    ASSERT_EQ(before.size(), 2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // both are taken: nothing left to choose
    EXPECT_TRUE(library(players[0]).isEmpty());
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[0]), nullptr);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[1]), nullptr);
}

TEST_F(DigMultipleTest, TheRestGoesToTheBottomWhenTheScriptSaysNothingAndRevealShowsEveryCard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Bottom");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1, 2}, done), Response::RespOk);
    QList<int> expected = before.mid(4);
    expected << before[0] << before[3]; // the Dryad and the Rock, in a random (here the first) order
    EXPECT_EQ(library(players[0]), expected);
    const QList<Event_GameLogNotice> notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_FALSE(notices.isEmpty());
    EXPECT_TRUE(QString::fromStdString(notices.last().reason())
                    .contains(QStringLiteral("revealed Test Dryad, Test Bear, Test Forest, Test Rock")));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, EveryPlayerPicksFromTheirOwnLibraryAndUndoRestoresAllOfThem)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Each");
    QList<int> before[3];
    for (int i = 0; i < 3; ++i) {
        arrangeStandard(players[i]);
        before[i] = library(players[i]);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Each player is asked in turn, about their own cards; nothing moves until the last has answered.
    const unsigned picks[3][2] = {{0, 1}, {1, 2}, {0, 2}}; // Dryad+Bear, Bear+Forest, Dryad+Forest
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(pendingId(), 0u) << i;
        for (int j = 0; j < 3; ++j) {
            EXPECT_EQ(library(players[j]), before[j]) << i << "/" << j;
        }
        GameEventStorage done;
        const auto code = answer(players[i], pendingId(), {picks[i][0], picks[i][1]}, done);
        EXPECT_EQ(code, Response::RespOk) << i;
    }
    EXPECT_EQ(pendingId(), 0u);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(library(players[i]), before[i].mid(4)) << i;
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::GRAVE)->getCards().size(), (i == 0 ? 1 : 0) + 2) << i;
    }
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(library(players[i]), before[i]) << i;
    }
}

TEST_F(DigMultipleTest, APlayerWithAnEmptyLibraryIsSkippedWhileTheOthersStillPick)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Each");
    QList<int> before[3];
    for (int i = 0; i < 3; ++i) {
        arrangeStandard(players[i]);
    }
    trimLibraryTo(players[1], 0);
    for (int i = 0; i < 3; ++i) {
        before[i] = library(players[i]);
    }
    ASSERT_TRUE(before[1].isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    while (pendingId() != 0) {
        // Whoever is asked picks the first two options (Dryad and Bear: a land and a creature).
        bool answered = false;
        for (int i = 0; i < 3 && !answered; ++i) {
            if (i == 1) {
                continue;
            }
            GameEventStorage tryDone;
            if (answer(players[i], pendingId(), {0, 1}, tryDone) == Response::RespOk) {
                answered = true;
            }
        }
        ASSERT_TRUE(answered);
    }
    EXPECT_TRUE(library(players[1]).isEmpty());
    EXPECT_EQ(library(players[0]), before[0].mid(4));
    EXPECT_EQ(library(players[2]), before[2].mid(4));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(library(players[i]), before[i]) << i;
    }
}

TEST_F(DigMultipleTest, ARestBlockedByAReplacementEffectStaysManual)
{
    startGame();
    putTable(players[0], "Test Limbo");
    Server_Card *spell = cast(players[0], "Test Dig Multi");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    (void)resolve(players[0], spell, ges);
    EXPECT_EQ(library(players[0]), before); // the move to the graveyard is one a replacement changes: nothing moved
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(DigMultipleTest, PicksCanGoOntoTheBattlefieldAndUndo)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Multi Field");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1, 2}, done), Response::RespOk); // Bear, Rock
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    EXPECT_EQ(table->getCards().size(), 2);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, DigUntilAmountFromAnSVarDigsUntilThatManyMatches)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig X");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]); // Dryad (land), Bear, Forest (land), Rock, ...
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    EXPECT_NE(hand->getCard(before[0]), nullptr);
    EXPECT_NE(hand->getCard(before[2]), nullptr);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::GRAVE)->getCard(before[1]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(3));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, DigUntilAmountOfZeroDigsNothingAndTheChainContinues)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Zero");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Only the spell itself is in the graveyard; nothing was dug into it.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[0]), nullptr); // the Draw ran
    EXPECT_EQ(library(players[0]), before.mid(1));
}

TEST_F(DigMultipleTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | "
                                                    "DestinationZone2$ Graveyard")),
              QStringList{});
    // Optional$ is the pick's minimum 0 (the resolver asks no yes/no in front of this API).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | "
                                                    "Optional$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | "
                                                      "ChangeLater$ True"))
                    .contains(QStringLiteral("param:DigMultiple.ChangeLater")));
    // T8-740: ChosenZone$ with the one-card ChooseAmount$ is read; alone (no ChooseAmount$) it stays manual.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | "
                                                      "ChooseAmount$ 1 | ChosenZone$ Battlefield"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | "
                                                       "ChosenZone$ Battlefield"))
                     .isEmpty());
    const QMap<QString, QString> svars{{"X", "Number$2"}};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Amount$ X"), false, &svars),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Amount$ X"))
                    .contains(QStringLiteral("dig:amount")));
}

} // namespace
