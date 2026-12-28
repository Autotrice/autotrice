/** @file counter_remove_up_to_test.cpp
 *  @brief RemoveCounter | UpTo$ True with a fixed number: the amount prompt (zero to N), a fixed kind, no
 *         counters, undo, and the form without UpTo. Scripts are made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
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
    {"hexer", "Name:Test Hexer\nManaCost:B B\nTypes:Creature Shaman\nPT:2/1\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 3 | UpTo$ True\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ CHARGE | CounterNum$ 2 | UpTo$ True\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 1 | UpTo$ True | "
              "SubAbility$ DBDraw\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hexer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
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

class CounterRemoveUpToTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode
    answerAmounts(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

} // namespace

TEST_F(CounterRemoveUpToTest, HandlerTakesUpToOnlyAndOnlyWhenSet)
{
    using rules::ScriptAbility;
    const auto handler = EffectHandlerRegistry::instance().find(QStringLiteral("RemoveCounter"));
    ASSERT_NE(handler, nullptr);
    EXPECT_TRUE(
        handler->handles(ScriptAbility::parse("SP$ RemoveCounter | CounterType$ CHARGE | CounterNum$ 4 | UpTo$ True")));
    EXPECT_TRUE(
        handler->handles(ScriptAbility::parse("SP$ RemoveCounter | CounterType$ Any | CounterNum$ 4 | UpTo$ True")));
    EXPECT_FALSE(handler->handles(ScriptAbility::parse("SP$ RemoveCounter | CounterType$ CHARGE | CounterNum$ 4")));
    EXPECT_FALSE(handler->handles(
        ScriptAbility::parse("SP$ RemoveCounter | CounterType$ CHARGE | CounterNum$ 4 | UpTo$ False")));
}

TEST_F(CounterRemoveUpToTest, FewerCountersThanNTopsTheAmountPrompt)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "OIL", 2);
    Server_Card *ability = activate(players[0], hexer, 0);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    ASSERT_NE(pendingId(), 0u);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().min(), 0);
    EXPECT_EQ(request.prompt().max(), 2);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2}, answered), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL"), 2);
}

TEST_F(CounterRemoveUpToTest, ZeroChosenRemovesNothing)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "OIL", 5);
    Server_Card *ability = activate(players[0], hexer, 0);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(requestOf(ges).prompt().max(), 3);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {0}, answered), Response::RespOk);
    EXPECT_EQ(refusalOf(answered), QString());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "OIL"), 5);
}

TEST_F(CounterRemoveUpToTest, TwoKindsShareTheLimit)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "OIL", 2);
    setCounter(players[1], bear, "P1P1", 4);
    Server_Card *ability = activate(players[0], hexer, 0);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(requestOf(ges).prompt().max(), 3);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {1, 2}, answered), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL") + countOf(bear, "P1P1"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL"), 2);
    EXPECT_EQ(countOf(bear, "P1P1"), 4);
}

TEST_F(CounterRemoveUpToTest, FixedKindIgnoresTheOtherKind)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "CHARGE", 5);
    setCounter(players[1], bear, "OIL", 4);
    Server_Card *ability = activate(players[0], hexer, 1);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(requestOf(ges).prompt().max(), 2);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2}, answered), Response::RespOk);
    EXPECT_EQ(countOf(bear, "CHARGE"), 3);
    EXPECT_EQ(countOf(bear, "OIL"), 4);
}

TEST_F(CounterRemoveUpToTest, NoCountersResolvesCleanlyAndLaterLinksRun)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *ability = activate(players[0], hexer, 2);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(CounterRemoveUpToTest, NOfOneStillAsksAndZeroIsAllowed)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "OIL", 3);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *ability = activate(players[0], hexer, 2);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(requestOf(ges).prompt().min(), 0);
    EXPECT_EQ(requestOf(ges).prompt().max(), 1);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {0}, answered), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL"), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(CounterRemoveUpToTest, WithoutUpToAFixedAnyTakesWhatIsThereAndUndoes)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "P1P1", 1);
    // Any with a fixed number and fewer counters than the amount takes the one that is there.
    Server_Card *any = activate(players[0], hexer, 3);
    ASSERT_EQ(arrow(players[0], any, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], any, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 1);
}

TEST_F(CounterRemoveUpToTest, WithoutUpToAFixedKindStaysWithTheBuiltInTable)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "P1P1", 2);
    Server_Card *fixed = activate(players[0], hexer, 4);
    ASSERT_EQ(arrow(players[0], fixed, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], fixed, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
}
