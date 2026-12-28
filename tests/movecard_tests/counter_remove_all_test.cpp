/** @file counter_remove_all_test.cpp
 *  @brief RemoveCounter with CounterNum$ All and Any: the support check, taking every counter, the amount prompt and
 *         undo. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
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
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ All | CounterNum$ All\n"
              "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ P1P1 | CounterNum$ All\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ Any | CounterNum$ Any\n"
              "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBStrip\n"
              "SVar:DBStrip:DB$ RemoveCounter | Defined$ Targeted | CounterType$ OIL | CounterNum$ All\n"
              "A:AB$ RemoveCounter | Cost$ 0 | ValidTgts$ Player | CounterType$ All | CounterNum$ All\n"
              "A:AB$ PutCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ CHARGE | CounterNum$ 1 | "
              "SubAbility$ DBWipe\n"
              "SVar:DBWipe:DB$ RemoveCounter | Defined$ Targeted | CounterType$ All | CounterNum$ All\n"},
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

class CounterRemoveAllTest : public ::testing::Test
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

    /// An arrow to a player: no target zone or card (server_abstract_player reads that as a player target).
    static Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *from, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int playerCounter(const Server_Player *player, const char *name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(name)) {
                return counter->getCount();
            }
        }
        return 0;
    }

    /// A player counter kind (experience, energy, ...) through the public command the client sends.
    static void createPlayerCounter(Server_Player *player, const QString &name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name.toStdString());
        cmd.set_radius(20);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
    }

    static void setPlayerCounter(Server_Player *player, int id, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(id);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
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

TEST_F(CounterRemoveAllTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    auto check = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    EXPECT_EQ(check("AB$ RemoveCounter | Cost$ T | ValidTgts$ Permanent | CounterType$ All | CounterNum$ All"),
              QStringList{});
    EXPECT_EQ(check("DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ All"), QStringList{});
    EXPECT_EQ(check("DB$ RemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ Any"), QStringList{});
    EXPECT_EQ(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ Any"), QStringList{});
    EXPECT_EQ(check("DB$ RemoveCounter | Defined$ Enchanted | CounterType$ All | CounterNum$ All"), QStringList{});
    EXPECT_FALSE(check("DB$ RemoveCounter | Defined$ You | CounterType$ POISON | CounterNum$ All").isEmpty());
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ All | CounterNum$ Any")
                    .contains(QStringLiteral("counter:RemoveCounter.type")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ All")
                    .contains(QStringLiteral("param:RemoveCounter.TargetMax")));
}

TEST_F(CounterRemoveAllTest, AllKindsLeaveTheTargetAndUndo)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "P1P1", 2);
    setCounter(players[1], bear, "OIL", 3);
    Server_Card *ability = activate(players[0], hexer, 0);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    EXPECT_EQ(countOf(bear, "OIL"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 2);
    EXPECT_EQ(countOf(bear, "OIL"), 3);
}

TEST_F(CounterRemoveAllTest, AllOfOneKindFromItself)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    setCounter(players[0], hexer, "P1P1", 4);
    setCounter(players[0], hexer, "OIL", 1);
    Server_Card *ability = activate(players[0], hexer, 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(hexer, "P1P1"), 0);
    EXPECT_EQ(countOf(hexer, "OIL"), 1);
    // With none of that kind left, it resolves and does nothing.
    Server_Card *again = activate(players[0], hexer, 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], again, ges2), Response::RespOk);
    EXPECT_EQ(refusalOf(ges2), QString());
}

TEST_F(CounterRemoveAllTest, DefinedCardLosesTheCountersNotTheSource)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], hexer, "OIL", 2);
    setCounter(players[1], bear, "OIL", 3);
    Server_Card *ability = activate(players[0], hexer, 3);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(bear, "OIL"), 0);
    EXPECT_EQ(countOf(hexer, "OIL"), 2);
}

TEST_F(CounterRemoveAllTest, AnyNumberAsksHowMany)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "OIL", 3);
    Server_Card *ability = activate(players[0], hexer, 2);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(countOf(bear, "OIL"), 3);
    GameEventStorage answered;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2}, answered), Response::RespOk);
    EXPECT_EQ(countOf(bear, "OIL"), 1);
}

// Life, the mana pool and the other bookkeeping entries share the counter map but are not counters (CR 119.1, 122.1).
TEST_F(CounterRemoveAllTest, PlayerRemovalKeepsLifeManaAndBookkeeping)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Player *victim = players[1];
    createPlayerCounter(victim, QStringLiteral("experience"), 2);
    createPlayerCounter(victim, QStringLiteral("energy"), 3);
    setPlayerCounter(victim, 1, 5); // the white mana counter
    const int life = victim->getLifeTotal();

    Server_Card *ability = activate(players[0], hexer, 4);
    ASSERT_EQ(arrowToPlayer(players[0], ability, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(victim->getLifeTotal(), life) << "life is not a counter";
    EXPECT_EQ(victim->getCounters().value(1)->getCount(), 5) << "the mana pool is not a counter";
    EXPECT_EQ(playerCounter(victim, "experience"), 0);
    EXPECT_EQ(playerCounter(victim, "energy"), 0);
}

// CounterType$ All reads every kind when the step runs, so a counter an earlier link of the same resolve added is
// removed too.
TEST_F(CounterRemoveAllTest, AllKindsRemovesCountersAnEarlierLinkAdded)
{
    startGame();
    Server_Card *hexer = put(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ability = activate(players[0], hexer, 5);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(countOf(bear, "CHARGE"), 0);
}
