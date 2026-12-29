/** @file t8_740_dig_family_keys_test.cpp
 *  @brief Dig/DigMultiple/DigUntil keys: RandomChange$, ChosenZone$ and OptionalNoDestination$. Scripts are made-up
 *         cards.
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

/// Every call answers differently, so a plan that rolls again lands on other cards than the one before it.
class CountingRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(min + (calls++ * 3) % (max - min + 1));
    }

private:
    int calls = 0;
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
    {"orc", "Name:Test Orc\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 4 | ChangeNum$ 3 | RandomChange$ True | "
            "DestinationZone$ Exile | LibraryPosition2$ 0 | DestinationZone2$ Library\n"},
    {"orc8", "Name:Test Orc8\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 8 | ChangeNum$ 4 | RandomChange$ True | "
             "DestinationZone$ Exile | LibraryPosition2$ 0 | DestinationZone2$ Library\n"},
    {"sel", "Name:Test Sel\nManaCost:G\nTypes:Sorcery\nA:SP$ DigMultiple | DigNum$ 4 | ChangeValid$ "
            "Creature,Artifact | SourceZone$ Library | ChooseAmount$ 1 | ChosenZone$ Battlefield | "
            "DestinationZone$ Hand | DestinationZone2$ Graveyard\n"},
    {"songs", "Name:Test Songs\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ "
              "Battlefield | OptionalFoundMove$ True | OptionalNoDestination$ Hand | RevealedDestination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dryad", "Test Bear", "Test Forest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Rock", "main");
    }
    for (const char *name : {"Test Orc", "Test Orc8", "Test Sel", "Test Songs"}) {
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

TEST_F(DigMultipleTest, RandomChangeExilesRandomCardsWithoutAskingAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Orc");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "the cards are drawn, not picked";
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    EXPECT_EQ(exile->getCards().size(), 3);
    // LowestRng draws the first card of what is left each time; the one left on top of the library is the last.
    EXPECT_EQ(library(players[0]).first(), before[3]);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, RandomChangeKeepsItsDrawWhenTheRestIsOrderedAfterwards)
{
    CountingRng countingRng;
    rng = &countingRng;
    startGame();
    Server_Card *spell = cast(players[0], "Test Orc8");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest order = requestOf(ges);
    ASSERT_EQ(order.prompt().options_size(), 4) << "the four cards left over are ordered by the player";
    GameEventStorage done;
    // Planning again with the answer must draw the same four cards, not refuse the answer as stale.
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {0, 1, 2, 3}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 4);
    EXPECT_EQ(library(players[0]).size(), before.size() - 4);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, ChosenZoneSendsOneChosenCardThereAndTheOthersToTheDestination)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Sel");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]); // Dryad, Bear, Forest, Rock
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1, 2}, second), Response::RespOk); // Bear, Rock
    const Event_PromptRequest which = requestOf(second);
    ASSERT_EQ(which.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], which.prompt().prompt_id(), {1}, done), Response::RespOk); // the Rock
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getName(), QStringLiteral("Test Rock"));
    EXPECT_NE(hand->getCard(before[1]), nullptr) << "the other chosen card goes to the hand";
    EXPECT_NE(grave->getCard(before[0]), nullptr);
    EXPECT_NE(grave->getCard(before[2]), nullptr);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, DecliningTheFoundCardSendsItToOptionalNoDestination)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Songs");
    arrangeStandard(players[0]);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk); // "no"
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    EXPECT_NE(hand->getCard(before[0]), nullptr) << "the Dryad goes to the hand";
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigMultipleTest, AcceptingTheFoundCardPutsItOntoTheBattlefield)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Songs");
    arrangeStandard(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

} // namespace

#include <libcockatrice/rules/script_support.h>

TEST(T8740DigFamilyKeys, TheKeysAreReadAndTheirLimitsStayManual)
{
    auto check = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr);
    };
    EXPECT_EQ(check("AB$ Dig | DigNum$ 8 | ChangeNum$ 4 | RandomChange$ True | DestinationZone$ Exile | "
                    "LibraryPosition2$ 0 | DestinationZone2$ Library"),
              QStringList{});
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | RandomChange$ True")
                    .contains(QStringLiteral("param:DigMultiple.RandomChange")));
    EXPECT_EQ(check("SP$ DigMultiple | DigNum$ 7 | ChangeValid$ Creature,Land | ChooseAmount$ 1 | "
                    "ChosenZone$ Battlefield | DestinationZone2$ Graveyard"),
              QStringList{});
    EXPECT_TRUE(check("SP$ DigMultiple | DigNum$ 7 | ChangeValid$ Creature,Land | ChosenZone$ Battlefield")
                    .contains(QStringLiteral("param:DigMultiple.ChosenZone")));
    EXPECT_EQ(check("DB$ DigUntil | Valid$ Aura | FoundDestination$ Battlefield | OptionalFoundMove$ True | "
                    "OptionalNoDestination$ Hand"),
              QStringList{});
    EXPECT_TRUE(check("DB$ DigUntil | Valid$ Aura | FoundDestination$ Battlefield | OptionalNoDestination$ Hand")
                    .contains(QStringLiteral("param:DigUntil.OptionalNoDestination")));
}
