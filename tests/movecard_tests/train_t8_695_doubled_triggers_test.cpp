/** @file train_t8_695_doubled_triggers_test.cpp
 *  @brief Tests for Venture (RING-VENTURE): the support check, entering a dungeon (a token in the command zone with a
 *         room counter), the room trigger on the stack, branching rooms, completing a dungeon, and undo. The card and
 *         the dungeons are made-up scripts.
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

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

}

RNG_Abstract *rng = nullptr;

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
    {"venture",
     "Name:Test Venture\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Venture | SpellDescription$ Venture into the dungeon.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"hama", "Name:Test Room Doubler\nManaCost:1 W U\nTypes:Creature Human Wizard\nPT:2/3\n"
             "S:Mode$ Panharmonicon | ValidMode$ RoomEntered | ValidCard$ Dungeon.YouOwn | ValidZone$ Command | "
             "Description$ Room abilities of dungeons you own trigger an additional time.\n"},
};

const char *kDungeons[][2] = {
    {"test_crypt",
     "Name:Test Crypt\nTypes:Dungeon\nK:Dungeon:Gate,Left,Right,Vault\n"
     "SVar:Gate:DB$ GainLife | LifeAmount$ 1 | RoomName$ Gate | NextRoom$ Left,Right | SpellDescription$ Gain 1 life.\n"
     "SVar:Left:DB$ GainLife | LifeAmount$ 2 | RoomName$ Left Hall | NextRoom$ Vault | SpellDescription$ Gain 2 life.\n"
     "SVar:Right:DB$ GainLife | LifeAmount$ 3 | RoomName$ Right Hall | NextRoom$ Vault | SpellDescription$ Gain 3 "
     "life.\n"
     "SVar:Vault:DB$ GainLife | LifeAmount$ 4 | RoomName$ Vault | SpellDescription$ Gain 4 life.\n"},
    {"test_tomb", "Name:Test Tomb\nTypes:Dungeon\nK:Dungeon:Door\n"
                  "SVar:Door:DB$ GainLife | LifeAmount$ 5 | RoomName$ Door | SpellDescription$ Gain 5 life.\n"},
    {"test_locked", "Name:Test Locked\nTypes:Dungeon\nK:Dungeon:Cell\n"
                    "K:You can't enter this dungeon unless you \"venture into Undercity.\"\n"
                    "SVar:Cell:DB$ GainLife | LifeAmount$ 6 | RoomName$ Cell | SpellDescription$ Gain 6 life.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Venture", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Room Doubler", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DoubledRoomsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &token : kDungeons) {
            server.library.addTokenScript(token[0], token[1]);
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
                          .commanderRules = commanderRules,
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
    static Server_Card *dungeonOf(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::COMMAND)->getCards();
        for (Server_Card *card : cards) {
            if (card->getTokenScript().startsWith(QLatin1String("test_"))) {
                return card;
            }
        }
        return nullptr;
    }

    static int roomOf(Server_Card *dungeon)
    {
        const int id = dungeon->counterIdForType(QStringLiteral("room"));
        return id >= 0 ? dungeon->getCounter(id) : 0;
    }

    static Server_Card *topOfStack(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// Resolves a new Test Venture of @p player; @p ges receives its events (a prompt, or the room trigger).
    Response::ResponseCode castVenture(Server_Player *player, GameEventStorage &ges)
    {
        // An earlier room's trigger sits on top of the stack; the next spell can only resolve once it is gone.
        while (Server_Card *top = topOfStack(player)) {
            if (!top->isOfferedTrigger()) {
                break;
            }
            GameEventStorage cleared;
            EXPECT_EQ(resolve(player, top, cleared), Response::RespOk);
        }
        return resolve(player, put(player, "Test Venture", ZoneNames::STACK), ges);
    }

    /// Answers the prompt in @p asked with option @p option.
    static void pick(Server_Player *player, const GameEventStorage &asked, unsigned option, GameEventStorage &next)
    {
        const Event_PromptRequest ask = requestOf(asked);
        ASSERT_TRUE(ask.has_prompt());
        ASSERT_EQ(answer(player, ask.prompt().prompt_id(), {option}, next), Response::RespOk);
    }

    /// Resolves @p card through the command pipeline, which offers the triggers its effects noted. The plain resolve
    /// helper calls the command directly and so sees none of them.
    static Response::ResponseCode resolveCommand(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameCommand command;
        *command.MutableExtension(Command_ResolveCard::ext) = cmd;
        return player->processGameCommand(command, rc, ges);
    }

    /// The trigger offer named @p name on @p player's stack, or null.
    static Server_Card *offerNamed(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int handSize(Server_Player *player)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
    }

    /// Ventures @p player into Test Tomb (one room), so its bottom room ability is on the stack.
    void enterTomb(Server_Player *player)
    {
        GameEventStorage first;
        ASSERT_EQ(castVenture(player, first), Response::RespOk);
        GameEventStorage entered;
        pick(player, first, 1, entered); // Test Tomb (keys are sorted)
        ASSERT_NE(dungeonOf(player), nullptr);
        ASSERT_EQ(dungeonOf(player)->getName(), QStringLiteral("Test Tomb"));
    }
};

} // namespace

namespace
{
int offersOnStack(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}
} // namespace

TEST_F(DoubledRoomsTest, RoomAbilityTriggersOnceWithoutADoubler)
{
    startGame();
    enterTomb(players[0]);
    EXPECT_EQ(offersOnStack(players[0]), 1);
}

TEST_F(DoubledRoomsTest, RoomEnteredDoublerOffersTheRoomAbilityTwiceAndUndoesAsOne)
{
    startGame();
    Server_Card *doubler = put(players[0], "Test Room Doubler", ZoneNames::TABLE);
    ASSERT_NE(doubler, nullptr);
    enterTomb(players[0]);
    EXPECT_EQ(offersOnStack(players[0]), 2);
    // One undo takes both offers and the dungeon back.
    GameEventStorage ignored;
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offersOnStack(players[0]), 0);
    EXPECT_EQ(dungeonOf(players[0]), nullptr);
}

TEST_F(DoubledRoomsTest, AnotherPlayersDoublerDoesNotCoverMyDungeon)
{
    startGame();
    put(players[1], "Test Room Doubler", ZoneNames::TABLE);
    enterTomb(players[0]);
    EXPECT_EQ(offersOnStack(players[0]), 1);
}

TEST_F(DoubledRoomsTest, TwoDoublersAddTwoMoreOffers)
{
    startGame();
    put(players[0], "Test Room Doubler", ZoneNames::TABLE);
    put(players[0], "Test Room Doubler", ZoneNames::TABLE);
    enterTomb(players[0]);
    EXPECT_EQ(offersOnStack(players[0]), 3);
}
