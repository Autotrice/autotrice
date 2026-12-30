/** @file static_phase_untap_cleanup_test.cpp
 *  @brief M1-3: Phase Static$ True at Untap and Cleanup (17 cards): M1-3: Phase Static$ True at Untap and Cleanup (17
 * cards) Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    // Printed Static$ True lines at the untap and cleanup steps, on their controller's own turn.
    {"untapper", "Name:Test Untapper\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
                 "T:Mode$ Phase | Phase$ Untap | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
                 "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ Cleanup | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
                "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // A chain that asks a question is not run.
    {"asker", "Name:Test Asker\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
              "T:Mode$ Phase | Phase$ Untap | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
              "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
              "Optional$ True\n"},
    // An ordinary (non-static) untap line is never offered.
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
              "T:Mode$ Phase | Phase$ Untap | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBGrow\n"
              "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // An effect on a chosen player that ends itself at that player's untap step / cleanup step.
    {"stun", "Name:Test Stun\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | Triggers$ Gone | Duration$ Permanent\n"
             "SVar:Gone:Mode$ Phase | Phase$ Untap | ValidPlayer$ Player.IsRemembered | TriggerZones$ Command | "
             "Static$ True | Execute$ ExileSelf\nSVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | "
             "Destination$ Exile\n"},
    {"taunt", "Name:Test Taunt\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | Triggers$ Gone | Duration$ Permanent\n"
              "SVar:Gone:Mode$ Phase | Phase$ Cleanup | ValidPlayer$ Player.IsRemembered | TriggerZones$ Command | "
              "Static$ True | Execute$ ExileSelf\nSVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | "
              "Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Untapper", "Test Sweeper", "Test Asker", "Test Plain", "Test Stun", "Test Taunt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticPhaseUntapCleanupTest : public ::testing::Test
{
public:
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int counters(const Server_Card *card)
{
    int total = 0;
    for (int n : card->getCounters()) {
        total += n;
    }
    return total;
}

int offers(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

/// A player-targeting Effect spell resolved by player 0 on player @p target.
void castOn(StaticPhaseUntapCleanupTest *t, Server_Player *caster, Server_Card *spell, int target)
{
    Command_CreateArrow arrow;
    arrow.set_start_player_id(caster->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(target);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(StaticPhaseUntapCleanupTest::resolve(caster, spell, resolveGes), Response::RespOk);
    (void)t;
}

TEST_F(StaticPhaseUntapCleanupTest, UntapLineRunsAtTheUntapStepWithItsOwnUndo)
{
    startGame();
    Server_Card *card = put(players[0], "Test Untapper");
    game->setActivePlayer(0);
    EXPECT_EQ(counters(card), 1);
    game->setActivePhase(3);
    game->setActivePhase(0); // the step was offered once this turn
    EXPECT_EQ(counters(card), 1);
    EXPECT_EQ(offers(players[0]), 0);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_TRUE(game->lastResolveRecord().noSpell);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(counters(card), 0);
}

TEST_F(StaticPhaseUntapCleanupTest, OtherPlayersUntapDoesNotRunIt)
{
    startGame();
    Server_Card *card = put(players[0], "Test Untapper");
    game->setActivePlayer(1);
    EXPECT_EQ(counters(card), 0);
}

TEST_F(StaticPhaseUntapCleanupTest, AutomationOffRunsNothing)
{
    startGame(false, false);
    Server_Card *card = put(players[0], "Test Untapper");
    game->setActivePlayer(0);
    EXPECT_EQ(counters(card), 0);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(StaticPhaseUntapCleanupTest, QuestionOrPlainLineIsNeitherRunNorOffered)
{
    startGame();
    Server_Card *asker = put(players[0], "Test Asker");
    Server_Card *plain = put(players[0], "Test Plain");
    game->setActivePlayer(0);
    EXPECT_EQ(counters(asker), 0);
    EXPECT_EQ(counters(plain), 0);
    EXPECT_EQ(offers(players[0]), 0) << "no priority at the untap step, so no ordinary offer either";
}

TEST_F(StaticPhaseUntapCleanupTest, CleanupLineRunsAsTheTurnEnds)
{
    startGame(true);
    Server_Card *card = put(players[0], "Test Sweeper");
    game->setActivePlayer(0);
    game->setActivePhase(3);
    EXPECT_EQ(counters(card), 0);
    game->endTurnToCleanup();
    EXPECT_EQ(counters(card), 1);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_NE(game->getActivePlayer(), 0);
    ASSERT_TRUE(game->hasResolveHistory());
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(counters(card), 0);
}

TEST_F(StaticPhaseUntapCleanupTest, EffectEndsAtTheRememberedPlayersUntapStep)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Stun", ZoneNames::STACK);
    castOn(this, players[0], spell, 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->markCommandStart(); // the turn change is a new command, not part of the cast
    game->setActivePlayer(2); // not the remembered player
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(offers(players[0]) + offers(players[1]), 0);
    ASSERT_TRUE(game->hasResolveHistory());
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "undo brings the ended effect back";
}

TEST_F(StaticPhaseUntapCleanupTest, EffectEndsAtTheRememberedPlayersCleanupStep)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    castOn(this, players[0], spell, 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1);
    game->setActivePhase(3);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "still there during the turn";
    game->endTurnToCleanup();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(StaticPhaseUntapCleanupTest, EffectStaysWithAutomationOff)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Stun", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
