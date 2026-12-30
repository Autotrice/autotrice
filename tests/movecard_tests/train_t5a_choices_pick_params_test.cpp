/** @file train_t5a_choices_pick_params_test.cpp
 *  @brief `PutCounter` with the pick parameters: Choices$ over several permanents (ChoiceAmount$, MinChoiceAmount$,
 *         DividedAsYouChoose$) and UpTo$ capped by MaxFromEffect$. Made-up cards.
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
    {"distributor",
     "Name:Test Distributor\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ PutCounter | Cost$ 0 | Choices$ Creature.YouCtrl | ChoiceTitle$ Choose creatures to distribute to | "
     "CounterType$ P1P1 | CounterNum$ 3 | ChoiceAmount$ 3 | MinChoiceAmount$ 1 | DividedAsYouChoose$ 3\n"},
    {"capped", "Name:Test Capped\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | UpTo$ True | MaxFromEffect$ 3 | CounterType$ P1P0 | "
               "CounterNum$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Distributor", "Test Capped", "Test Bear", "Test Owl"}) {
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

class ChoicesPickParamsTest : public ::testing::Test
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

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }
};

TEST_F(ChoicesPickParamsTest, PickedPermanentsSplitTheCounterTotal)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *owl = put(players[0], QStringLiteral("Test Owl"));
    Server_Card *distributor = put(players[0], QStringLiteral("Test Distributor"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(owl, nullptr);
    ASSERT_NE(distributor, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(distributor, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);

    // First the pick: both creatures, in any order.
    const Event_PromptRequest pick = requestOf(asked);
    ASSERT_EQ(pick.prompt().options_size(), 2);
    Command_PromptResponse reply;
    reply.set_prompt_id(pick.prompt().prompt_id());
    reply.add_option(0);
    reply.add_option(1);
    GameEventStorage split;
    ASSERT_EQ(answer(reply, split), Response::RespOk);

    // Then the split of the three counters: one to the first option, two to the second.
    const Event_PromptRequest divide = requestOf(split);
    ASSERT_EQ(divide.prompt().options_size(), 2);
    Command_PromptResponse amounts;
    amounts.set_prompt_id(divide.prompt().prompt_id());
    amounts.add_amount(1);
    amounts.add_amount(2);
    GameEventStorage done;
    ASSERT_EQ(answer(amounts, done), Response::RespOk);

    EXPECT_EQ(countersOf(bear, "P1P1") + countersOf(owl, "P1P1"), 3);
    EXPECT_TRUE((countersOf(bear, "P1P1") == 1 && countersOf(owl, "P1P1") == 2) ||
                (countersOf(bear, "P1P1") == 2 && countersOf(owl, "P1P1") == 1));

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
    EXPECT_EQ(countersOf(owl, "P1P1"), 0);
}

TEST_F(ChoicesPickParamsTest, UpToIsCappedByMaxFromEffect)
{
    startGame();
    Server_Card *capped = put(players[0], QStringLiteral("Test Capped"));
    ASSERT_NE(capped, nullptr);

    // First activation: ask 0..2, answer 1.
    GameEventStorage activated;
    ASSERT_EQ(activate(capped, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(stackTop(), asked), Response::RespOk);
    const Event_PromptRequest first = requestOf(asked);
    ASSERT_EQ(first.prompt().options_size(), 1);
    EXPECT_EQ(first.prompt().options(0).max(), 2);
    Command_PromptResponse one;
    one.set_prompt_id(first.prompt().prompt_id());
    one.add_amount(1);
    GameEventStorage done;
    ASSERT_EQ(answer(one, done), Response::RespOk);
    EXPECT_EQ(countersOf(capped, "P1P0"), 1);

    // Second activation: still up to 2 (max 3 in total), answer 2.
    GameEventStorage activatedAgain;
    ASSERT_EQ(activate(capped, activatedAgain), Response::RespOk);
    GameEventStorage askedAgain;
    ASSERT_EQ(resolve(stackTop(), askedAgain), Response::RespOk);
    const Event_PromptRequest second = requestOf(askedAgain);
    ASSERT_EQ(second.prompt().options_size(), 1);
    EXPECT_EQ(second.prompt().options(0).max(), 2);
    Command_PromptResponse two;
    two.set_prompt_id(second.prompt().prompt_id());
    two.add_amount(2);
    ASSERT_EQ(answer(two, done), Response::RespOk);
    EXPECT_EQ(countersOf(capped, "P1P0"), 3);

    // Undo puts the second activation's counters back.
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(capped, "P1P0"), 1);

    // Third activation with one counter already there: still up to 2, answer 2 to reach the maximum.
    GameEventStorage activatedThird;
    ASSERT_EQ(activate(capped, activatedThird), Response::RespOk);
    GameEventStorage askedThird;
    ASSERT_EQ(resolve(stackTop(), askedThird), Response::RespOk);
    const Event_PromptRequest third = requestOf(askedThird);
    ASSERT_EQ(third.prompt().options_size(), 1);
    EXPECT_EQ(third.prompt().options(0).max(), 2);
    Command_PromptResponse twoMore;
    twoMore.set_prompt_id(third.prompt().prompt_id());
    twoMore.add_amount(2);
    GameEventStorage doneAgain;
    ASSERT_EQ(answer(twoMore, doneAgain), Response::RespOk);
    EXPECT_EQ(countersOf(capped, "P1P0"), 3);

    // Fourth activation: the maximum is reached, so nothing is asked and nothing is added.
    GameEventStorage activatedFourth;
    ASSERT_EQ(activate(capped, activatedFourth), Response::RespOk);
    GameEventStorage askedFourth;
    ASSERT_EQ(resolve(stackTop(), askedFourth), Response::RespOk);
    EXPECT_EQ(requestOf(askedFourth).prompt().options_size(), 0);
    EXPECT_EQ(countersOf(capped, "P1P0"), 3);
}

} // namespace
