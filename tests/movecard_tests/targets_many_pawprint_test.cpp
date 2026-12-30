/** @file targets_many_pawprint_test.cpp
 *  @brief A4: Draw / GainLife / LoseLife / Mill with several target players, and Charm Pawprint$ (weighted modes
 *         whose total may not pass the budget). Uses made-up scripts only.
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"draw2", "Name:Test Draw Two\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Draw | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | NumCards$ 1\n"},
    {"life3", "Name:Test Life Many\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ GainLife | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 3 | LifeAmount$ 6\n"},
    {"lose2", "Name:Test Lose Two\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ LoseLife | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | LifeAmount$ 3\n"},
    {"mill2", "Name:Test Mill Two\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Mill | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | NumCards$ 2\n"},
    {"paw", "Name:Test Paw\nManaCost:2 G\nTypes:Sorcery\n"
            "A:SP$ Charm | Choices$ DBLife,DBDraw | CharmNum$ 3 | MinCharmNum$ 0 | CanRepeatModes$ True | Pawprint$ 3\n"
            "SVar:DBLife:DB$ GainLife | Pawprint$ 1 | LifeAmount$ 2 | SpellDescription$ Gain 2 life.\n"
            "SVar:DBDraw:DB$ Draw | Pawprint$ 2 | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Draw Two", "Test Life Many", "Test Lose Two", "Test Mill Two", "Test Paw"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsManyPawprintTest : public ::testing::Test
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *name)
    {
        return int(zone(player, name)->getCards().size());
    }

    static void arrowTo(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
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
};

TEST_F(TargetsManyPawprintTest, EachTargetPlayerDrawsAndUndoRestoresBoth)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draw Two", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowTo(players[0], spell, players[1]);
    arrowTo(players[0], spell, players[2]);
    const int hand0 = count(players[0], ZoneNames::HAND);
    const int hand1 = count(players[1], ZoneNames::HAND);
    const int hand2 = count(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1 + 1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2 + 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0); // the caster is not a target
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2);
}

TEST_F(TargetsManyPawprintTest, GainLifeAndLoseLifeActOnEveryTargetedPlayer)
{
    startGame();
    Server_Card *gain = put(players[0], "Test Life Many", ZoneNames::STACK);
    ASSERT_NE(gain, nullptr);
    arrowTo(players[0], gain, players[0]);
    arrowTo(players[0], gain, players[1]);
    arrowTo(players[0], gain, players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], gain, ges), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(life(p), 46);
    }
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(life(p), 40);
    }
    Server_Card *lose = put(players[0], "Test Lose Two", ZoneNames::STACK);
    ASSERT_NE(lose, nullptr);
    arrowTo(players[0], lose, players[1]);
    arrowTo(players[0], lose, players[2]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], lose, ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(life(players[2]), 37);
}

TEST_F(TargetsManyPawprintTest, MillTakesCardsFromEachTargetedLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mill Two", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowTo(players[0], spell, players[1]);
    arrowTo(players[0], spell, players[2]);
    const int deck1 = count(players[1], ZoneNames::DECK);
    const int deck2 = count(players[2], ZoneNames::DECK);
    const int deck0 = count(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deck2 - 2);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deck2);
}

TEST_F(TargetsManyPawprintTest, NoTargetsChosenDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Life Many", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges); // with no arrows the effect has nobody to act on
    for (Server_Player *p : players) {
        EXPECT_EQ(life(p), 40);
    }
}

TEST_F(TargetsManyPawprintTest, PawprintPicksMayNotWeighMoreThanTheBudget)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Paw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage over; // Draw (2) + Draw (2) = 4 > 3
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {1, 1}, over), Response::RespOk);
    GameEventStorage overMixed; // Draw (2) + Life (1) + Life (1) = 4 > 3
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {1, 0, 0}, overMixed), Response::RespOk);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage fits; // Draw (2) + Life (1) = 3
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1, 0}, fits), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(life(players[0]), 42);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(TargetsManyPawprintTest, PawprintLifeModeMayRepeatUpToTheBudget)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Paw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    GameEventStorage fits;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0, 0, 0}, fits), Response::RespOk);
    EXPECT_EQ(life(players[0]), 46);
}

TEST_F(TargetsManyPawprintTest, AutomationOffLeavesTheSpellManual)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Draw Two", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowTo(players[0], spell, players[1]);
    arrowTo(players[0], spell, players[2]);
    const int hand1 = count(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1);
}

} // namespace
