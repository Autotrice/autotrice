/** @file t6_choices_pick_params_test.cpp
 *  @brief `RemoveCounter` with a Choices$ pool: the caster picks permanents and the counters come off each of them
 *         (a fixed number, or `CounterNum$ Any` asking how many per permanent), with ChoiceAmount$, MinChoiceAmount$,
 *         ChoiceOptional$ and RememberAmount$. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"owl", "Name:Test Owl\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\n"},
    {"taker", "Name:Test Taker\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ Any | "
              "ChoiceAmount$ 2 | MinChoiceAmount$ 0 | RememberAmount$ True\n"},
    {"stripper", "Name:Test Stripper\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                 "ChoiceAmount$ 2 | ChoiceOptional$ True\n"},
    {"zoned", "Name:Test Zoned\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | ChoiceZone$ Battlefield | "
              "CounterType$ P1P1 | CounterNum$ 1\n"},
    {"gatherer", "Name:Test Gatherer\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ RemoveCounter | Cost$ 0 | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                 "ChoiceOptional$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Taker", "Test Stripper", "Test Zoned", "Test Gatherer", "Test Bear", "Test Owl"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ChoicesPickParamsT6Test : public ::testing::Test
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

    /// Moves the first card called @p name from the library onto the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            return table->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type("P1P1");
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answer(Command_PromptResponse reply, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(reply, rc, ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    static int countersOf(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }
};

TEST_F(ChoicesPickParamsT6Test, AnyTakesTheAnsweredNumberFromEachPickedPermanent)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *taker = put(players[0], QStringLiteral("Test Taker"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(taker, nullptr);
    setCounter(players[0], bear, 3);
    setCounter(players[0], owl, 1);

    GameEventStorage activated;
    ASSERT_EQ(activate(taker, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);

    // First the pick: both creatures.
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    Command_PromptResponse reply;
    reply.set_prompt_id(pick.prompt().prompt_id());
    reply.add_option(0);
    reply.add_option(1);
    GameEventStorage amountsAsked;
    ASSERT_EQ(answer(reply, amountsAsked), Response::RespOk);

    // Then how many come off each: two from the bear, one from the owl.
    const Event_PromptRequest amounts = requestOf(amountsAsked);
    ASSERT_EQ(amounts.prompt().options_size(), 2);
    Command_PromptResponse howMany;
    howMany.set_prompt_id(amounts.prompt().prompt_id());
    howMany.add_amount(2);
    howMany.add_amount(1);
    GameEventStorage done;
    ASSERT_EQ(answer(howMany, done), Response::RespOk);

    EXPECT_EQ(countersOf(bear), 1);
    EXPECT_EQ(countersOf(owl), 0);

    // Undo puts both back.
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear), 3);
    EXPECT_EQ(countersOf(owl), 1);
}

TEST_F(ChoicesPickParamsT6Test, AnOptionalPickMayBeEmptyAndAFixedNumberComesOffThePickedOne)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *stripper = put(players[0], QStringLiteral("Test Stripper"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(stripper, nullptr);
    setCounter(players[0], bear, 2);
    setCounter(players[0], owl, 1);

    // An empty pick: nothing is asked after it and nothing changes.
    GameEventStorage activated;
    ASSERT_EQ(activate(stripper, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    ASSERT_EQ(pick.prompt().min(), 0);
    Command_PromptResponse none;
    none.set_prompt_id(pick.prompt().prompt_id());
    GameEventStorage empty;
    ASSERT_EQ(answer(none, empty), Response::RespOk);
    EXPECT_EQ(requestOf(empty).prompt().options_size(), 0);
    EXPECT_EQ(countersOf(bear), 2);
    EXPECT_EQ(countersOf(owl), 1);

    // One picked permanent gets one counter off, without a second question.
    GameEventStorage activatedAgain;
    ASSERT_EQ(activate(stripper, activatedAgain), Response::RespOk);
    GameEventStorage askedAgain;
    ASSERT_EQ(resolve(stackTop(), askedAgain), Response::RespOk);
    const Event_PromptRequest again = requestOf(askedAgain);
    ASSERT_EQ(again.prompt().options_size(), 2);
    Command_PromptResponse one;
    one.set_prompt_id(again.prompt().prompt_id());
    one.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(answer(one, done), Response::RespOk);
    EXPECT_EQ(requestOf(done).prompt().options_size(), 0);
    EXPECT_EQ(countersOf(bear), 2);
    EXPECT_EQ(countersOf(owl), 0);
}

TEST_F(ChoicesPickParamsT6Test, AnOptionalPickWithoutACapTakesAnyNumber)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *gatherer = put(players[0], QStringLiteral("Test Gatherer"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(gatherer, nullptr);
    setCounter(players[0], bear, 2);
    setCounter(players[0], owl, 2);

    GameEventStorage activated;
    ASSERT_EQ(activate(gatherer, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);
    // ChoiceOptional$ with no ChoiceAmount$ is "any number": both permanents may be picked.
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    EXPECT_EQ(pick.prompt().min(), 0);
    EXPECT_EQ(pick.prompt().max(), 2);
    Command_PromptResponse reply;
    reply.set_prompt_id(pick.prompt().prompt_id());
    reply.add_option(0);
    reply.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(answer(reply, done), Response::RespOk);
    EXPECT_EQ(countersOf(bear), 1);
    EXPECT_EQ(countersOf(owl), 1);
}

TEST_F(ChoicesPickParamsT6Test, AnExplicitBattlefieldChoiceZoneIsThePool)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *zoned = put(players[0], QStringLiteral("Test Zoned"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(zoned, nullptr);
    setCounter(players[0], bear, 2);

    // One permanent in the pool: the pick is not asked, but ChoiceZone$ Battlefield must still resolve.
    GameEventStorage activated;
    ASSERT_EQ(activate(zoned, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);
    EXPECT_EQ(requestOf(asked).prompt().options_size(), 0);
    EXPECT_EQ(countersOf(bear), 1);
}

} // namespace
