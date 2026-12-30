/** @file timetravel_test.cpp
 *  @brief TimeTravel: add or remove a time counter on each suspended card or permanent. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"travel", "Name:Test Travel\nManaCost:1 U\nTypes:Sorcery\nA:SP$ TimeTravel\n"},
    {"travel3", "Name:Test Travel Three\nManaCost:1 U\nTypes:Sorcery\nA:SP$ TimeTravel | Amount$ 3\n"},
    {"suspender", "Name:Test Suspender\nManaCost:U\nTypes:Sorcery\nK:Suspend:3:1 U\nA:SP$ Draw | NumCards$ 1\n"},
    {"doubling_season",
     "Name:Doubling Season\nManaCost:4 G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
     "EffectOnly$ True | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\nSVar:Y:ReplaceCount$CounterNum/Twice\n"},
    // A line the server can't apply: the cause is one it can't read.
    {"oddline", "Name:Test Odd Line\nManaCost:2\nTypes:Artifact\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                "ReplaceWith$ Odd\nSVar:Odd:DB$ RollDice | Sides$ 6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Travel", "main");
    deck.addCard("Test Travel Three", "main");
    deck.addCard("Test Suspender", "main");
    deck.addCard("Doubling Season", "main");
    deck.addCard("Test Odd Line", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TimetravelTest : public ::testing::Test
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

int timeOf(const Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("time")));
}

Response::ResponseCode answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    cmd.add_option(option);
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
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

bool promptSent(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            return true;
        }
    }
    return false;
}

// Option indexes: 0 add, 1 remove, 2 leave.
TEST_F(TimetravelTest, AddsToAPermanentAndRemovesFromASuspendedCardThenUndoes)
{
    startGame();
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *suspended = put(players[0], "Test Suspender", ZoneNames::EXILE);
    Server_Card *plain = put(players[0], "Test Bear", ZoneNames::TABLE);        // no time counter: not asked about
    Server_Card *notSuspended = put(players[0], "Test Bear", ZoneNames::EXILE); // a time counter is not enough
    ASSERT_TRUE(permanent && suspended && plain && notSuspended);
    ASSERT_TRUE(permanent->setCounterByType("time", 2));
    ASSERT_TRUE(suspended->setCounterByType("time", 3));
    ASSERT_TRUE(notSuspended->setCounterByType("time", 4));

    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Travel", ZoneNames::STACK), first), Response::RespOk);
    const Event_PromptRequest q1 = requestOf(first);
    EXPECT_EQ(q1.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(q1.prompt().options_size(), 3);
    EXPECT_EQ(q1.prompt().options(0).card_id(), permanent->getId());
    EXPECT_EQ(timeOf(permanent), 2) << "nothing changes until answered";

    GameEventStorage second;
    ASSERT_EQ(answer(players[0], q1.prompt().prompt_id(), 0, second), Response::RespOk);
    const Event_PromptRequest q2 = requestOf(second);
    ASSERT_EQ(q2.prompt().options_size(), 3);
    EXPECT_EQ(q2.prompt().options(0).card_id(), suspended->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], q2.prompt().prompt_id(), 1, done), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 3);
    EXPECT_EQ(timeOf(suspended), 2);
    EXPECT_EQ(timeOf(plain), 0);
    EXPECT_EQ(timeOf(notSuspended), 4) << "a time counter alone is not suspended";

    // Changed by hand since the resolve: undo refuses and changes nothing.
    ASSERT_TRUE(suspended->setCounterByType("time", 9));
    GameEventStorage refused;
    EXPECT_EQ(undoResolve(players[0], refused), Response::RespContextError);
    EXPECT_EQ(timeOf(permanent), 3);
    ASSERT_TRUE(suspended->setCounterByType("time", 2));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 2);
    EXPECT_EQ(timeOf(suspended), 3);
}

// #4451: an added counter is put like any other, so Doubling Season makes it two; a removed one is just one. The line
// is about permanents, so the suspended card gets one.
TEST_F(TimetravelTest, CounterLinesChangeOnlyWhatIsAddedToAPermanent)
{
    startGame();
    ASSERT_NE(put(players[0], "Doubling Season"), nullptr);
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *suspended = put(players[0], "Test Suspender", ZoneNames::EXILE);
    ASSERT_TRUE(permanent && suspended);
    ASSERT_TRUE(permanent->setCounterByType("time", 1));
    ASSERT_TRUE(suspended->setCounterByType("time", 1));
    GameEventStorage last;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Travel Three", ZoneNames::STACK), last), Response::RespOk);
    // Three passes over both cards. The permanent: add, add, remove. The suspended card: add, leave, leave.
    for (const unsigned option : {0U, 0U, 0U, 2U, 1U, 2U}) {
        GameEventStorage next;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, option, next), Response::RespOk);
    }
    EXPECT_EQ(timeOf(permanent), 4) << "1 + 2 + 2 - 1";
    EXPECT_EQ(timeOf(suspended), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 1);
    EXPECT_EQ(timeOf(suspended), 1);
}

TEST_F(TimetravelTest, ALineTheServerCantApplyLeavesTheAddingToThePlayers)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Odd Line"), nullptr);
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    ASSERT_TRUE(permanent->setCounterByType("time", 2));
    Server_Card *spell = put(players[0], "Test Travel", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);
    GameEventStorage adding;
    (void)answer(players[0], requestOf(first).prompt().prompt_id(), 0, adding);
    EXPECT_EQ(timeOf(permanent), 2);
    EXPECT_EQ(spell->getZone(), zone(players[0], ZoneNames::STACK)) << "the spell waits to be resolved by hand";
    // Taking one off is nothing the line is about.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], spell, again), Response::RespOk);
    GameEventStorage removing;
    ASSERT_EQ(answer(players[0], requestOf(again).prompt().prompt_id(), 1, removing), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 1);
}

TEST_F(TimetravelTest, AnAmountRepeatsThePassAndUndoesAsOneUnit)
{
    startGame();
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    ASSERT_TRUE(permanent->setCounterByType("time", 1));

    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Travel Three", ZoneNames::STACK), first), Response::RespOk);
    // Three passes, each asking about the same permanent again: 1 -> 2 -> 3 -> 4.
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], requestOf(first).prompt().prompt_id(), 0, second), Response::RespOk);
    const Event_PromptRequest q2 = requestOf(second);
    ASSERT_EQ(q2.prompt().options(0).card_id(), permanent->getId());
    GameEventStorage third;
    ASSERT_EQ(answer(players[0], q2.prompt().prompt_id(), 0, third), Response::RespOk);
    const Event_PromptRequest q3 = requestOf(third);
    ASSERT_EQ(q3.prompt().options(0).card_id(), permanent->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], q3.prompt().prompt_id(), 0, done), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 4);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 1) << "the passes are one undo step";
}

TEST_F(TimetravelTest, LeavingItAsItIsChangesNothing)
{
    startGame();
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    ASSERT_TRUE(permanent->setCounterByType("time", 2));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Travel", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), 2, done), Response::RespOk);
    EXPECT_EQ(timeOf(permanent), 2);
}

TEST_F(TimetravelTest, OnlyOwnCardsAndControlledPermanentsAreAsked)
{
    startGame();
    Server_Card *theirsOnTable = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirsInExile = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(theirsOnTable && theirsInExile);
    ASSERT_TRUE(theirsOnTable->setCounterByType("time", 1));
    ASSERT_TRUE(theirsInExile->setCounterByType("time", 1));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Travel", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(promptSent(ges)) << "nothing of the caster's has a time counter: no question";
    EXPECT_EQ(timeOf(theirsOnTable), 1);
    EXPECT_EQ(timeOf(theirsInExile), 1);
}

TEST_F(TimetravelTest, AutomationOffLeavesItManual)
{
    startGame(false, false);
    Server_Card *permanent = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    ASSERT_TRUE(permanent->setCounterByType("time", 2));
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Travel", ZoneNames::STACK), ges),
              Response::RespFunctionNotAllowed);
    EXPECT_FALSE(promptSent(ges));
    EXPECT_EQ(timeOf(permanent), 2);
}

} // namespace
