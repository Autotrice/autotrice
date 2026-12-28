/** @file venture_rooms_test.cpp
 *  @brief Dungeon rooms that need targets, and venturing for a player other than the caster
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"venture",
     "Name:Test Venture\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Venture | SpellDescription$ Venture into the dungeon.\n"},
    {"chosen_venture", "Name:Test Chosen Venture\nManaCost:1 W\nTypes:Sorcery\n"
                       "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBV\n"
                       "SVar:DBV:DB$ Venture | Defined$ ChosenPlayer\n"},
    {"bad_venture", "Name:Test Bad Venture\nManaCost:1 W\nTypes:Sorcery\n"
                    "A:SP$ Venture | Defined$ ChosenPlayer\n"},
};

// A one-room dungeon whose room ability needs a target.
const char *kDungeons[][2] = {
    {"test_pit", "Name:Test Pit\nTypes:Dungeon\nK:Dungeon:Pit\n"
                 "SVar:Pit:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | RoomName$ Pit | "
                 "SpellDescription$ Test Pit deals 1 damage to target creature.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Venture", "main");
        deck.addCard("Test Chosen Venture", "main");
        deck.addCard("Test Bad Venture", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VentureRoomsTest : public ::testing::Test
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
        for (const auto &[path, text] : kDungeons) {
            server.library.addTokenScript(path, text);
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

TEST_F(VentureRoomsTest, TargetedRoomResolvesOnTheChosenTargetAndUndoRestoresIt)
{
    startGame(true);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *venture = put(players[0], "Test Venture", ZoneNames::STACK);
    ASSERT_NE(venture, nullptr);
    GameEventStorage entered;
    ASSERT_EQ(resolve(players[0], venture, entered), Response::RespOk);

    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_FALSE(stack->getCards().isEmpty());
    Server_Card *trigger = stack->getCards().last();
    ASSERT_TRUE(trigger->isOfferedTrigger());

    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(trigger->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], trigger, resolved), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(VentureRoomsTest, TargetedRoomWithoutATargetChangesNothing)
{
    startGame(true);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *venture = put(players[0], "Test Venture", ZoneNames::STACK);
    GameEventStorage entered;
    ASSERT_EQ(resolve(players[0], venture, entered), Response::RespOk);
    Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(trigger->isOfferedTrigger());

    GameEventStorage resolved;
    resolve(players[0], trigger, resolved);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(VentureRoomsTest, DefinedChosenPlayerVenturesForThatPlayerAndUndoRestoresIt)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Chosen Venture", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            request = item->getGameEvent().GetExtension(Event_PromptRequest::ext);
            break;
        }
    }
    ASSERT_EQ(request.prompt().options_size(), 2);
    const int chosenId = request.prompt().options(1).player_id();
    Server_Player *chosen = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() == chosenId) {
            chosen = p;
        }
    }
    ASSERT_NE(chosen, nullptr);
    ASSERT_NE(chosen, players[0]);

    Command_PromptResponse answer;
    answer.set_prompt_id(request.prompt().prompt_id());
    answer.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage answered;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, answered), Response::RespOk);

    // The chosen player ventured, not the caster.
    EXPECT_EQ(zone(chosen, ZoneNames::COMMAND)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::COMMAND)->getCards().isEmpty());
    ASSERT_FALSE(zone(chosen, ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(zone(chosen, ZoneNames::STACK)->getCards().last()->isOfferedTrigger());

    // One undo by the caster reverses the whole venture on the chosen player.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(zone(chosen, ZoneNames::COMMAND)->getCards().isEmpty());
    for (Server_Card *c : zone(chosen, ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(c->isOfferedTrigger());
    }
}

TEST_F(VentureRoomsTest, DefinedChosenPlayerWithNobodyChosenRefusesAndRecordsAGap)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Bad Venture", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    QString reason;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            const auto &n = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
            if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reason = QString::fromStdString(n.reason());
            }
        }
    }
    EXPECT_TRUE(reason.contains("ChosenPlayer")) << reason.toStdString();
    int gaps = 0;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.card == QStringLiteral("Test Bad Venture")) {
            gaps += gap.count;
        }
    }
    EXPECT_GE(gaps, 1);
    for (Server_Player *p : players) {
        EXPECT_TRUE(zone(p, ZoneNames::COMMAND)->getCards().isEmpty());
    }
}

TEST_F(VentureRoomsTest, AutomationOffLeavesTheDungeonAlone)
{
    startGame(true, /*automate=*/false);
    Server_Card *venture = put(players[0], "Test Venture", ZoneNames::STACK);
    ASSERT_NE(venture, nullptr);
    GameEventStorage ges;
    resolve(players[0], venture, ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::COMMAND)->getCards().isEmpty());
}

} // namespace
